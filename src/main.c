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
static LPDIRECT3DTEXTURE8 s_tex[2];
static int s_cur;
static int s_sharp = 1;                                   /* 1 = whole-number scaling with point sampling, 0 = smooth 4:3; right stick click toggles */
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
        pp.BackBufferFormat = D3DFMT_X8R8G8B8; pp.BackBufferCount = 2;      /* triple buffering: one long frame no longer misses a vsync */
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
    { int i; for (i = 0; i < 2; i++) if (FAILED(IDirect3DDevice8_CreateTexture(s_dev, 256, 256, 1, 0, D3DFMT_LIN_X8R8G8B8, D3DPOOL_DEFAULT, &s_tex[i]))) { tt_log("[video] CreateTexture failed"); return 0; } }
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


/* ---------------------------------------------------------------- timing overlay */
static int s_overlay = 1;                                 /* left stick click toggles */
static char s_ov[5][40];                                  /* text lines, refreshed once per stats window */

static const struct { char c; u8 r[7]; } FONT[] = {
    {'0',{14,17,19,21,25,17,14}},{'1',{4,12,4,4,4,4,14}},{'2',{14,17,1,2,4,8,31}},{'3',{30,1,1,14,1,1,30}},
    {'4',{2,6,10,18,31,2,2}},{'5',{31,16,30,1,1,17,14}},{'6',{6,8,16,30,17,17,14}},{'7',{31,1,2,4,8,8,8}},
    {'8',{14,17,17,14,17,17,14}},{'9',{14,17,17,15,1,2,12}},{'.',{0,0,0,0,0,12,12}},
    {'A',{14,17,17,31,17,17,17}},{'C',{14,17,16,16,16,17,14}},{'E',{31,16,16,30,16,16,31}},{'F',{31,16,16,30,16,16,16}},
    {'G',{14,17,16,23,17,17,15}},{'M',{17,27,21,21,17,17,17}},{'P',{30,17,17,30,16,16,16}},{'R',{30,17,17,30,20,18,17}},
    {'S',{15,16,16,14,1,1,30}},{'U',{17,17,17,17,17,17,14}},{'X',{17,17,10,4,10,17,17}},{'V',{17,17,17,17,17,10,4}},
    {'T',{31,4,4,4,4,4,4}},{'O',{14,17,17,17,17,17,14}},{'I',{14,4,4,4,4,4,14}},{'N',{17,25,21,19,17,17,17}},
    {'L',{16,16,16,16,16,16,31}},{'K',{17,18,20,24,20,18,17}},{'D',{30,17,17,17,17,17,30}},{'B',{30,17,17,30,17,17,30}},{'H',{17,17,17,31,17,17,17}},
    {'/',{1,1,2,4,8,16,16}},{'=',{0,0,31,0,31,0,0}},{':',{0,12,12,0,12,12,0}},
};

static void ov_text(u8 *base, int pitch, int x, int y, const char *t) {
    for (; *t && x + 6 <= SNES_W; t++, x += 6) {
        const u8 *r = NULL; int row, col, i;
        for (i = 0; i < (int)(sizeof FONT / sizeof FONT[0]); i++) if (FONT[i].c == *t) { r = FONT[i].r; break; }
        if (!r) continue;
        for (row = 0; row < 7; row++) for (col = 0; col < 5; col++)
            if (r[row] & (16 >> col)) ((u32 *)(base + (size_t)(y + row) * pitch))[x + col] = 0xFFFFFF00u;   /* yellow */
    }
}

static void ov_draw(u8 *base, int pitch, int lines) {
    int y, x, i;
    if (!s_overlay) return;
    for (y = 2; y < 2 + 5 * 9 + 3 && y < lines; y++)       /* dark backing box */
        for (x = 2; x < SNES_W - 2; x++) ((u32 *)(base + (size_t)y * pitch))[x] = 0;
    for (i = 0; i < 5; i++) ov_text(base, pitch, 5, 5 + i * 9, s_ov[i]);
}

static void video_draw(void) {
    D3DLOCKED_RECT lr; int y, lines = g.ppu.fb_lines ? g.ppu.fb_lines : 224;
    float dw, dh, x0, y0;
    Vtx v[4];
    LPDIRECT3DTEXTURE8 tex;
    s_cur ^= 1; tex = s_tex[s_cur];                       /* alternate textures so the GPU is never still reading the one we write */
    if (SUCCEEDED(IDirect3DTexture8_LockRect(tex, 0, &lr, NULL, 0))) {
        for (y = 0; y < lines; y++) memcpy((u8 *)lr.pBits + (size_t)y * lr.Pitch, g.ppu.fb + y * SNES_W, SNES_W * 4);
        ov_draw((u8 *)lr.pBits, (int)lr.Pitch, lines);
        IDirect3DTexture8_UnlockRect(tex, 0);
    }
    if (s_sharp) {                                          /* whole-number scale: every source pixel is exactly the same size on screen */
        int sc = s_w / 256 < s_h / lines ? s_w / 256 : s_h / lines;
        if (sc < 1) sc = 1;
        dw = (float)(256 * sc); dh = (float)(lines * sc);
        x0 = (float)((s_w - 256 * sc) / 2); y0 = (float)((s_h - lines * sc) / 2);
    } else {                                                /* smooth 4:3 */
        dh = (float)s_h; dw = dh * 4.0f / 3.0f;
        x0 = ((float)s_w - dw) * 0.5f; y0 = 0.0f;
    }
    v[0].x = x0;      v[0].y = y0;      v[0].u = 0;   v[0].v = 0;
    v[1].x = x0 + dw; v[1].y = y0;      v[1].u = 256; v[1].v = 0;
    v[2].x = x0;      v[2].y = y0 + dh; v[2].u = 0;   v[2].v = (float)lines;
    v[3].x = x0 + dw; v[3].y = y0 + dh; v[3].u = 256; v[3].v = (float)lines;
    { int i; for (i = 0; i < 4; i++) { v[i].z = 0.0f; v[i].rhw = 1.0f; } }
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_MINFILTER, s_sharp ? D3DTEXF_POINT : D3DTEXF_LINEAR);
    IDirect3DDevice8_SetTextureStageState(s_dev, 0, D3DTSS_MAGFILTER, s_sharp ? D3DTEXF_POINT : D3DTEXF_LINEAR);
    IDirect3DDevice8_Clear(s_dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
    IDirect3DDevice8_BeginScene(s_dev);
    IDirect3DDevice8_SetTexture(s_dev, 0, (LPDIRECT3DBASETEXTURE8)tex);
    IDirect3DDevice8_DrawPrimitiveUP(s_dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
    IDirect3DDevice8_EndScene(s_dev);
    IDirect3DDevice8_Present(s_dev, NULL, NULL, NULL, NULL);
}

/* ---------------------------------------------------------------- input */
static HANDLE s_pad;

static u16 read_pad(void) {
    XINPUT_STATE st; u16 m = 0; static int lt_prev, rt_prev;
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
        { int lt = (w & XINPUT_GAMEPAD_LEFT_THUMB) != 0; if (lt && !lt_prev) s_overlay ^= 1; lt_prev = lt; }
        { int rt = (w & XINPUT_GAMEPAD_RIGHT_THUMB) != 0; if (rt && !rt_prev) s_sharp ^= 1; rt_prev = rt; }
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
static int s_au_sent, s_au_dropped, s_au_failed;      /* packet counters for the log */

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
    if (s_stream) DirectSoundDoWork();          /* dsound defers work until the title calls this, do it every frame */
    s_out_acc += (double)OUT_RATE / frame_hz;
    out = (int)s_out_acc; s_out_acc -= out;
    if (!s_stream || in <= 0 || out <= 0) return;
    if (out > PKT_MAX_SAMPLES) out = PKT_MAX_SAMPLES;
    for (i = 0; i < NPKT; i++) if (s_pkt_status[i] != XMEDIAPACKET_STATUS_PENDING) { slot = i; break; }
    if (slot < 0) { s_au_dropped++; return; }   /* stream is full: drop this frame's audio */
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
            if (FAILED(IDirectSoundStream_Process(s_stream, &xmp, NULL))) { s_pkt_status[slot] = XMEDIAPACKET_STATUS_SUCCESS; s_au_failed++; }
            else s_au_sent++;
        }
    }
}

/* sent climbing with done close behind = the stream is playing. done stuck and dropped climbing = packets never complete */
static void audio_log(void) {
    int i, pending = 0;
    if (!s_stream) return;
    for (i = 0; i < NPKT; i++) if (s_pkt_status[i] == XMEDIAPACKET_STATUS_PENDING) pending++;
    tt_log("[audio] sent %d done %d dropped %d failed %d", s_au_sent, s_au_sent - pending, s_au_dropped, s_au_failed);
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

static u64 prof_ticks(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return (u64)t.QuadPart; }

void __cdecl main(void) {
    LARGE_INTEGER freq, last, now, t0, t1, wstart; double acc = 0, step = 1.0 / 60.0988, hz = 60.0;
    double draw_ms = 0, draw_n = 0, rend_ms = 0, rend_n = 0, samp_ms = 0, max_ms = 0; int frames = 0, shown = 0, wframes = 0, samples = 0, skipped = 0, tot_skipped = 0;
    u64 ppu0 = 0, apu0 = 0, sec0[4] = {0, 0, 0, 0};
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
    QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last); wstart = last;
    strcpy(s_ov[0], "MEASURING"); s_ov[1][0] = s_ov[2][0] = s_ov[3][0] = s_ov[4][0] = 0;
    for (;;) {
        double dt; int todo, k;
        QueryPerformanceCounter(&now);
        dt = (double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart; last = now;
        if (dt > 0.1) dt = 0.1;
        acc += dt;
        snes_set_pad(0, read_pad());
        (void)step; (void)acc; todo = 1;                         /* locked to the display: Present blocks on vsync, one emulated frame per refresh */
        for (k = 0; k < todo; k++) {
            int last_of_batch = (k == todo - 1), sample;
            double ms;
            g.skip_render = !last_of_batch;                      /* only the frame we are about to show gets drawn */
            sample = s_overlay && last_of_batch && (frames & 7) == 0;
            g.prof_hook = sample ? prof_ticks : NULL;            /* the timer calls themselves cost, so profile 1 frame in 8 */
            QueryPerformanceCounter(&t0);
            snes_run_frame();
            QueryPerformanceCounter(&t1);
            ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            if (last_of_batch) { rend_ms += ms; rend_n += 1; if (sample) { samp_ms += ms; samples++; } if (ms > max_ms) max_ms = ms; }
            else skipped++;
            audio_push(hz);
            acc -= step; frames++; wframes++;
            if (wframes == 60) {                                 /* refresh the overlay text once per 60 emulated frames */
                double secs = (double)(now.QuadPart - wstart.QuadPart) / (double)freq.QuadPart;
                double tk = samples ? 1000.0 / (double)freq.QuadPart / samples : 0;
                double tot = rend_n ? rend_ms / rend_n : 0, ppu = (double)(g.prof_ppu - ppu0) * tk, apu = (double)(g.prof_apu - apu0) * tk;
                double cpu = samples ? samp_ms / samples - ppu - apu : 0;
                int fps10 = (int)(60.0 / secs * 10.0 + 0.5);
                if (cpu < 0) cpu = 0;
                { double m = 60.0 / secs; if (m > 49.0 && m < 61.0) hz = m; }   /* audio follows the real refresh rate */
                _snprintf(s_ov[0], sizeof s_ov[0], "EMU %d.%d MS  MAX %d.%d", (int)tot, (int)(tot * 10) % 10, (int)max_ms, (int)(max_ms * 10) % 10);
                _snprintf(s_ov[1], sizeof s_ov[1], "CPU %d.%d  PPU %d.%d  APU %d.%d", (int)cpu, (int)(cpu * 10) % 10, (int)ppu, (int)(ppu * 10) % 10, (int)apu, (int)(apu * 10) % 10);
                _snprintf(s_ov[2], sizeof s_ov[2], "SPEED %d.%d FPS  SKIP %d", fps10 / 10, fps10 % 10, skipped);
                { double dm = draw_n ? draw_ms / draw_n : 0;
                  _snprintf(s_ov[3], sizeof s_ov[3], "BUDGET 16.6 MS %d PCT  DRAW %d.%d", (int)(tot / 16.64 * 100.0), (int)dm, (int)(dm * 10) % 10); draw_ms = 0; draw_n = 0; }
                { double q[4]; int j; for (j = 0; j < 4; j++) { q[j] = (double)(g.prof_sec[j] - sec0[j]) * tk; sec0[j] = g.prof_sec[j]; }
                  _snprintf(s_ov[4], sizeof s_ov[4], "BG %d.%d SPR %d.%d CMP %d.%d FIN %d.%d", (int)q[0], (int)(q[0] * 10) % 10, (int)q[1], (int)(q[1] * 10) % 10, (int)q[2], (int)(q[2] * 10) % 10, (int)q[3], (int)(q[3] * 10) % 10); }
                tt_log("[ovl] %s | %s | %s | %s", s_ov[0], s_ov[1], s_ov[2], s_ov[4]);
                tot_skipped += skipped;
                audio_log();
                wframes = 0; rend_ms = 0; rend_n = 0; samp_ms = 0; max_ms = 0; samples = 0; skipped = 0;
                ppu0 = g.prof_ppu; apu0 = g.prof_apu; wstart = now;
            }
        }
        { LARGE_INTEGER d0, d1; QueryPerformanceCounter(&d0); video_draw(); QueryPerformanceCounter(&d1); draw_ms += (double)(d1.QuadPart - d0.QuadPart) * 1000.0 / (double)freq.QuadPart; draw_n += 1; shown++; }
        if (frames && (frames % 600) == 0 && todo) tt_log("[run] emulated %d shown %d skipped-renders %d", frames, shown, tot_skipped);
    }
}
