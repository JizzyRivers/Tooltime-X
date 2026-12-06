/* main.c - Tooltime-X: Home Improvement (SNES) on the original Xbox, RXDK host layer.
 * Runs the portable core in src/snes/ one frame per vblank; D3D8 draws the 256x224 frame, XInput is the pad,
 * a DirectSound stream plays the DSP output resampled 32 kHz -> 48 kHz. */
#include <xtl.h>
#include <xboxkrnl/xboxkrnl.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "snes/snes.h"

#define TITLE_DIR "E:\\UDATA\\54540001\\"
#define ROM_PATH  "D:\\data\\rom.sfc"

#ifndef XC_VIDEO_FLAGS_HDTV_720p
#define XC_VIDEO_FLAGS_HDTV_720p 0x00020000
#endif

/* ---------------------------------------------------------------- log */
static HANDLE s_log = INVALID_HANDLE_VALUE;
static void log_init(void) {
    ANSI_STRING dr, tg;
    RtlInitAnsiString(&dr, "\\??\\E:"); RtlInitAnsiString(&tg, "\\Device\\Harddisk0\\Partition1\\");
    IoCreateSymbolicLink(&dr, &tg);
    CreateDirectoryA("E:\\UDATA", NULL); CreateDirectoryA("E:\\UDATA\\54540001", NULL);
    s_log = CreateFileA(TITLE_DIR "tt.log", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}
static void tt_log(const char *fmt, ...) {
    char b[300]; va_list ap; int n; DWORD w;
    va_start(ap, fmt); n = _vsnprintf(b, sizeof b - 2, fmt, ap); va_end(ap);
    if (n < 0) n = sizeof b - 2;
    b[n++] = '\n';
    if (s_log != INVALID_HANDLE_VALUE) { WriteFile(s_log, b, (DWORD)n, &w, NULL); FlushFileBuffers(s_log); }
}

/* ---------------------------------------------------------------- video */
static LPDIRECT3D8 s_d3d;
static LPDIRECT3DDEVICE8 s_dev;
static LPDIRECT3DTEXTURE8 s_tex;
static int s_w, s_h;

typedef struct { float x, y, z, rhw; float u, v; } Vtx;
#define FVF (D3DFVF_XYZRHW | D3DFVF_TEX1)

static int video_init(void) {
    D3DPRESENT_PARAMETERS pp; HRESULT hr; DWORD flags = XGetVideoFlags();
    int hd = (flags & XC_VIDEO_FLAGS_HDTV_720p) != 0;
    tt_log("[video] XGetVideoFlags %08lx -> %s", (unsigned long)flags, hd ? "720p" : "480");
    Direct3D_SetPushBufferSize(512 * 1024, 64 * 1024);
    s_d3d = Direct3DCreate8(D3D_SDK_VERSION);
    if (!s_d3d) return 0;
    for (;;) {
        memset(&pp, 0, sizeof pp);
        s_w = hd ? 1280 : 640; s_h = hd ? 720 : 480;
        pp.BackBufferWidth = s_w; pp.BackBufferHeight = s_h;
        pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 1;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        if (hd) pp.Flags = D3DPRESENTFLAG_PROGRESSIVE | D3DPRESENTFLAG_WIDESCREEN;
        pp.FullScreen_RefreshRateInHz = 60;
        pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
        hr = IDirect3D8_CreateDevice(s_d3d, 0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &s_dev);
        if (SUCCEEDED(hr)) break;
        tt_log("[video] %dx%d failed %08lx", s_w, s_h, (unsigned long)hr);
        if (!hd) return 0;
        hd = 0;
    }
    if (FAILED(IDirect3DDevice8_CreateTexture(s_dev, 256, 256, 1, 0, D3DFMT_LIN_X8R8G8B8, D3DPOOL_DEFAULT, &s_tex))) { tt_log("[video] CreateTexture failed"); return 0; }
    IDirect3DDevice8_SetVertexShader(s_dev, FVF);
    IDirect3DDevice8_SetRenderState(s_dev, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice8_SetRenderState(s_dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(s_dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(s_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    tt_log("[video] up: %dx%d", s_w, s_h);
    return 1;
}

static void video_draw(void) {
    D3DLOCKED_RECT lr; int y, lines = g.ppu.fb_lines ? g.ppu.fb_lines : 224;
    float dh = (float)s_h, dw = dh * 4.0f / 3.0f;          /* 4:3 picture, pillarboxed */
    float x0 = ((float)s_w - dw) * 0.5f, y0 = 0.0f;
    Vtx v[4];
    if (SUCCEEDED(IDirect3DTexture8_LockRect(s_tex, 0, &lr, NULL, 0))) {
        for (y = 0; y < lines; y++) memcpy((u8 *)lr.pBits + (size_t)y * lr.Pitch, g.ppu.fb + y * SNES_W, SNES_W * 4);
        IDirect3DTexture8_UnlockRect(s_tex, 0);
    }
    v[0].x = x0;      v[0].y = y0;      v[0].u = 0;   v[0].v = 0;
    v[1].x = x0 + dw; v[1].y = y0;      v[1].u = 256; v[1].v = 0;
    v[2].x = x0;      v[2].y = y0 + dh; v[2].u = 0;   v[2].v = (float)lines;
    v[3].x = x0 + dw; v[3].y = y0 + dh; v[3].u = 256; v[3].v = (float)lines;
    { int i; for (i = 0; i < 4; i++) { v[i].z = 0.0f; v[i].rhw = 1.0f; } }
    IDirect3DDevice8_Clear(s_dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    IDirect3DDevice8_BeginScene(s_dev);
    IDirect3DDevice8_SetTexture(s_dev, 0, (LPDIRECT3DBASETEXTURE8)s_tex);
    IDirect3DDevice8_DrawPrimitiveUP(s_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
    IDirect3DDevice8_EndScene(s_dev);
    IDirect3DDevice8_Present(s_dev, NULL, NULL, NULL, NULL);
}

/* ---------------------------------------------------------------- input */
static HANDLE s_pad;

static u16 read_pad(void) {
    XINPUT_STATE st; u16 m = 0;
    if (!s_pad) s_pad = XInputOpen(XDEVICE_TYPE_GAMEPAD, 0, XDEVICE_NO_SLOT, NULL);
    if (!s_pad || XInputGetState(s_pad, &st) != ERROR_SUCCESS) return 0;
    {
        const XINPUT_GAMEPAD *p = &st.Gamepad; WORD w = p->wButtons;
        if (w & XINPUT_GAMEPAD_DPAD_UP) m |= PAD_UP;
        if (w & XINPUT_GAMEPAD_DPAD_DOWN) m |= PAD_DOWN;
        if (w & XINPUT_GAMEPAD_DPAD_LEFT) m |= PAD_LEFT;
        if (w & XINPUT_GAMEPAD_DPAD_RIGHT) m |= PAD_RIGHT;
        if (p->sThumbLX < -16000) m |= PAD_LEFT;
        if (p->sThumbLX > 16000) m |= PAD_RIGHT;
        if (p->sThumbLY > 16000) m |= PAD_UP;
        if (p->sThumbLY < -16000) m |= PAD_DOWN;
        if (w & XINPUT_GAMEPAD_START) m |= PAD_START;
        if (w & XINPUT_GAMEPAD_BACK) m |= PAD_SELECT;
        /* Xbox face layout mirrors the SNES diamond: A=B (bottom), X=Y (left), B=A (right), Y=X (top) */
        if (p->bAnalogButtons[XINPUT_GAMEPAD_A] > 64) m |= PAD_B;
        if (p->bAnalogButtons[XINPUT_GAMEPAD_X] > 64) m |= PAD_Y;
        if (p->bAnalogButtons[XINPUT_GAMEPAD_B] > 64) m |= PAD_A;
        if (p->bAnalogButtons[XINPUT_GAMEPAD_Y] > 64) m |= PAD_X;
        if (p->bAnalogButtons[XINPUT_GAMEPAD_LEFT_TRIGGER] > 64 || p->bAnalogButtons[XINPUT_GAMEPAD_WHITE] > 64) m |= PAD_L;
        if (p->bAnalogButtons[XINPUT_GAMEPAD_RIGHT_TRIGGER] > 64 || p->bAnalogButtons[XINPUT_GAMEPAD_BLACK] > 64) m |= PAD_R;
    }
    return m;
}

/* ---------------------------------------------------------------- audio */
#define OUT_RATE 48000
#define NPKT 8
#define PKT_MAX_SAMPLES 1024
static LPDIRECTSOUNDSTREAM s_stream;
static s16 s_pkt[NPKT][PKT_MAX_SAMPLES * 2];
static DWORD s_pkt_status[NPKT];
static DWORD s_pkt_size[NPKT];
static double s_out_acc;

static int audio_init(void) {
    WAVEFORMATEX wfx; DSSTREAMDESC d; HRESULT hr; LPDIRECTSOUND ds;
    if (FAILED(DirectSoundCreate(NULL, &ds, NULL))) { tt_log("[audio] DirectSoundCreate failed"); return 0; }
    memset(&wfx, 0, sizeof wfx);
    wfx.wFormatTag = WAVE_FORMAT_PCM; wfx.nChannels = 2; wfx.nSamplesPerSec = OUT_RATE; wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 4; wfx.nAvgBytesPerSec = OUT_RATE * 4;
    memset(&d, 0, sizeof d);
    d.dwMaxAttachedPackets = NPKT; d.lpwfxFormat = &wfx;
    hr = DirectSoundCreateStream(&d, &s_stream);
    if (FAILED(hr)) { tt_log("[audio] CreateStream failed %08lx", (unsigned long)hr); s_stream = NULL; return 0; }
    { int i; for (i = 0; i < NPKT; i++) s_pkt_status[i] = XMEDIAPACKET_STATUS_SUCCESS; }
    tt_log("[audio] stream up (%d Hz)", OUT_RATE);
    return 1;
}

/* resample this frame's DSP output (32 kHz) to exactly one video frame of 48 kHz audio */
static void audio_push(double frame_hz) {
    int in = g.audio_count, out, i, slot = -1;
    static s16 prev_l, prev_r;
    s_out_acc += (double)OUT_RATE / frame_hz;
    out = (int)s_out_acc; s_out_acc -= out;
    if (!s_stream || in <= 0 || out <= 0) return;
    if (out > PKT_MAX_SAMPLES) out = PKT_MAX_SAMPLES;
    for (i = 0; i < NPKT; i++) if (s_pkt_status[i] != XMEDIAPACKET_STATUS_PENDING) { slot = i; break; }
    if (slot < 0) return;                       /* stream is full: drop this frame's audio */
    {
        s16 *dst = s_pkt[slot]; double step = (double)in / out, pos = 0; int k;
        for (k = 0; k < out; k++, pos += step) {
            int i0 = (int)pos; double f = pos - i0; int i1 = i0 + 1;
            s16 l0 = i0 > 0 ? g.audio[(i0 - 1) * 2] : prev_l, r0 = i0 > 0 ? g.audio[(i0 - 1) * 2 + 1] : prev_r;
            s16 l1, r1;
            if (i1 > in) i1 = in;
            l1 = g.audio[(i1 - 1) * 2]; r1 = g.audio[(i1 - 1) * 2 + 1];
            dst[k * 2] = (s16)(l0 + (l1 - l0) * f); dst[k * 2 + 1] = (s16)(r0 + (r1 - r0) * f);
        }
        prev_l = g.audio[(in - 1) * 2]; prev_r = g.audio[(in - 1) * 2 + 1];
        s_pkt_status[slot] = XMEDIAPACKET_STATUS_PENDING; s_pkt_size[slot] = 0;
        {   XMEDIAPACKET xmp; memset(&xmp, 0, sizeof xmp);
            xmp.pvBuffer = dst; xmp.dwMaxSize = (DWORD)out * 4; xmp.pdwStatus = &s_pkt_status[slot]; xmp.pdwCompletedSize = &s_pkt_size[slot];
            if (FAILED(IDirectSoundStream_Process(s_stream, &xmp, NULL))) s_pkt_status[slot] = XMEDIAPACKET_STATUS_SUCCESS;
        }
    }
}

/* ---------------------------------------------------------------- rom + main */
static u8 *load_rom(u32 *size) {
    HANDLE h = CreateFileA(ROM_PATH, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD sz, rd; u8 *buf;
    if (h == INVALID_HANDLE_VALUE) return NULL;
    sz = GetFileSize(h, NULL);
    if ((sz & 0x3FF) == 0x200) { SetFilePointer(h, 0x200, NULL, FILE_BEGIN); sz -= 0x200; }   /* strip a copier header */
    buf = (u8 *)malloc(sz);
    if (!buf) { CloseHandle(h); return NULL; }
    ReadFile(h, buf, sz, &rd, NULL); CloseHandle(h);
    *size = sz;
    return buf;
}

void __cdecl main(void) {
    LARGE_INTEGER freq, last, now, t0, t1; double acc = 0, step = 1.0 / 60.0988, emu_ms = 0, emu_max = 0; int frames = 0, shown = 0;
    u8 *rom; u32 rsz;
    log_init();
    tt_log("[boot] Tooltime-X");
    XInitDevices(0, NULL);
    if (!video_init()) { tt_log("[boot] no video"); for (;;) Sleep(1000); }
    rom = load_rom(&rsz);
    if (!rom) { tt_log("[boot] cannot read " ROM_PATH); for (;;) Sleep(1000); }
    tt_log("[boot] rom %lu bytes", (unsigned long)rsz);
    snes_load(rom, rsz); snes_reset();
    audio_init();
    QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last);
    for (;;) {
        double dt; int ran = 0;
        QueryPerformanceCounter(&now);
        dt = (double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart; last = now;
        if (dt > 0.1) dt = 0.1;
        acc += dt;
        snes_set_pad(0, read_pad());
        while (acc >= step && ran < 3) {
            QueryPerformanceCounter(&t0);
            snes_run_frame();
            QueryPerformanceCounter(&t1);
            { double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart; emu_ms += ms; if (ms > emu_max) emu_max = ms; }
            audio_push(60.0988);
            acc -= step; ran++; frames++;
        }
        if (ran == 3) acc = 0;                                  /* too slow: don't spiral */
        video_draw(); shown++;
        if (frames && (frames % 300) == 0 && ran) {
            tt_log("[run] frames %d shown %d emu avg %.2f ms max %.2f ms (budget 16.64)", frames, shown, emu_ms / 300.0, emu_max);
            emu_ms = 0; emu_max = 0;
        }
    }
}
