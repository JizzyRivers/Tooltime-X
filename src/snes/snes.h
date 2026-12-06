/* snes.h - minimal SNES core for Tooltime-X: 65816 + PPU + SPC700/DSP, LoROM only.
 * Portable C, no OS calls; the Xbox host layer lives in src/main.c. */
#ifndef SNES_H
#define SNES_H

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;

#define SNES_W 256
#define SNES_H_MAX 239

/* joypad bit layout (as in $4218/$4219 auto-read) */
#define PAD_B      0x8000
#define PAD_Y      0x4000
#define PAD_SELECT 0x2000
#define PAD_START  0x1000
#define PAD_UP     0x0800
#define PAD_DOWN   0x0400
#define PAD_LEFT   0x0200
#define PAD_RIGHT  0x0100
#define PAD_A      0x0080
#define PAD_X      0x0040
#define PAD_L      0x0020
#define PAD_R      0x0010

typedef struct {
    u16 a, x, y, s, d, pc;
    u8 db, pb, p, e;
    u8 stp, wai;
} cpu_t;

typedef struct {
    u8 ram[0x10000];
    u8 dsp[128];
    u16 pc; u8 a, x, y, sp, psw;
    u8 in[4];            /* ports written by the main CPU, read by the SPC */
    u8 out[4];           /* ports written by the SPC, read by the main CPU */
    u8 ctrl, dspaddr, f8, f9;
    u8 tdiv[3], tout[3], tcnt[3], ten[3]; u16 tsub[3];
    int rom_enabled;
    int cycles;          /* cycles owed (positive = SPC is ahead) */
    u64 clock;           /* SPC cycles executed (for catch-up) */
    int dsp_div;
    /* DSP state */
    struct {
        int state;       /* 0 attack,1 decay,2 sustain,3 release */
        int env;
        int on;
        u16 brr_addr;    /* address of current block */
        int brr_pos;     /* fixed point 12 fractional bits, index into smp[] */
        s16 smp[3 + 16]; /* 3 history + 16 decoded */
        int hist1, hist2;
        int kon_delay;
        int end_pending;
        int out;         /* last output (post-envelope) for pitch modulation */
        int lastend;
    } v[8];
    int counter;
    int noise;
    int echo_pos, echo_len;
    s16 fir_l[8], fir_r[8]; int fir_pos;
} apu_t;

typedef struct {
    u8 vram[0x10000];
    u8 oam[544];
    u8 cgram[512];
    u16 cgc[256];            /* cgram as RGB555 for speed */
    /* registers */
    u8 inidisp, obsel, bgmode, mosaic, bgsc[4], bgnba[2];
    u16 bghofs[4], bgvofs[4];
    u8 bgofs_latch, bghofs_prev;
    u8 vmain; u16 vmadd; u16 vram_latch;
    u8 m7sel; s16 m7a, m7b, m7c, m7d, m7x, m7y; s16 m7hofs, m7vofs; u8 m7latch;
    u8 cgadd; u8 cg_latch; int cg_flip;
    u8 w12sel, w34sel, wobjsel, wh0, wh1, wh2, wh3, wbglog, wobjlog;
    u8 tm, ts, tmw, tsw, cgwsel, cgadsub, setini;
    u16 fixed_r, fixed_g, fixed_b;
    u16 oamadd, oamadd_rot; u8 oam_latch;
    u8 ophct_flip, opvct_flip; u16 hcount, vcount; u8 stat78_latch;
    u8 ppu1_open, ppu2_open;
    int mpy;
    /* frame output */
    u32 fb[SNES_W * SNES_H_MAX];
    u8 pal_dirty, lbright;
    u32 lpal[256];
    int fb_lines;
} ppu_t;

typedef struct {
    u8 ctrl, dest, abus_l, abus_h, abus_b, size_l, size_h, indbank, hdma_a_l, hdma_a_h, hdma_line, unused;
    u8 hdma_on, hdma_do, hdma_rep;
    int hdma_done;
    u32 hdma_addr; u32 hdma_ind;
} dma_t;

typedef struct {
    cpu_t cpu;
    apu_t apu;
    ppu_t ppu;
    dma_t dma[8];
    u8 *rom; u32 romsize;
    u8 sram[0x8000]; int sram_present;
    u8 wram[0x20000];
    u8 *rpage[4096];
    u8 *wpage[4096];
    /* timing */
    s32 mclk;               /* master clocks elapsed in current scanline */
    int line, nlines;
    int frame;
    int overscan;
    /* cpu-visible registers */
    u8 nmitimen, rdnmi, timeup, hvbjoy, rdio, wrio;
    u16 htime, vtime;
    u8 wmpya, wmpyb, wrdivl, wrdivh, wrdivb; u16 rddiv, rdmpy;
    u32 wmadd;
    u8 memsel;
    u8 mdr;
    int nmi_pending, irq_line, irq_pending;
    int nmi_flag_hold;
    u16 joy[4];             /* host buttons for pad 1..2 */
    u16 joyauto[4];
    u32 joyser[2]; u8 joystrobe;
    u8 dma_en, hdma_en;
    int hdma_active;
    /* multiply/divide busy emulation ignored */
    /* audio out */
    s16 audio[2 * 2048]; int audio_count;
    u64 total_mclk;
    /* optional profiling: host sets prof_hook to a monotonic tick source; ticks accumulate per section */
    int skip_render;        /* host sets this on frames that will not be shown: PPU line rendering is skipped */
    u64 (*prof_hook)(void);
    u64 prof_ppu, prof_apu;
    u64 prof_sec[4];        /* inside the PPU: BG decode, sprites, compose, final pixels */
} snes_t;

extern snes_t g;
extern int snes_trace;

/* core API */
int  snes_load(const u8 *rom, u32 size);   /* copies pointer (caller keeps data alive) */
void snes_reset(void);
void snes_run_frame(void);
void snes_set_pad(int pad, u16 buttons);

/* internal modules */
void cpu_reset(void);
void cpu_run_until(s32 mclk_limit);
u8   cpu_bus_read(u32 addr);                 /* no timing, for debugging */
void bus_init(void);
u8   io_read(u32 addr);
void io_write(u32 addr, u8 v);
void ppu_init(void);
void ppu_reset(void);
u8   ppu_read(u32 reg);
void ppu_write(u32 reg, u8 v);
void ppu_render_line(int line);
void apu_init(void);
void apu_reset(void);
u8   apu_port_read(int p);
void apu_port_write(int p, u8 v);
void apu_run_to(u64 mclk_total);
void dma_run_general(u8 mask);
void dma_hdma_init(void);
void dma_hdma_line(void);

#endif
