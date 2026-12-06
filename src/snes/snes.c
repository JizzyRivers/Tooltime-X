/* snes.c - memory map (LoROM), I/O registers, DMA/HDMA and the scanline scheduler. */
#include "snes.h"
#include <string.h>

snes_t g;
int snes_trace;

#define LINE_CLOCKS 1364
#define RENDER_CLOCK 1112

static u32 mirror_addr(u32 addr, u32 size) {
    u32 base = 0, mask = 1u << 23;
    if (!size) return 0;
    while (addr >= size) {
        while (!(addr & mask)) mask >>= 1;
        addr -= mask;
        if (size > mask) { size -= mask; base += mask; }
        mask >>= 1;
    }
    return base + addr;
}

void bus_init(void) {
    int p;
    for (p = 0; p < 4096; p++) {
        u32 bank = p >> 4, off = (u32)(p & 0xF) << 12;
        u8 *rp = 0, *wp = 0;
        u32 b7 = bank & 0x7F;
        if (b7 == 0x7E || b7 == 0x7F) {
            if (bank == 0x7E || bank == 0x7F) { rp = wp = g.wram + ((bank - 0x7E) << 16) + off; }
        }
        if (!rp) {
            if ((bank < 0x40) || (bank >= 0x80 && bank < 0xC0)) {
                if (off < 0x2000) { rp = wp = g.wram + off; }
                else if (off < 0x8000) { rp = wp = 0; }
                else rp = g.rom + mirror_addr(((b7 & 0x3F) << 15) | (off & 0x7FFF), g.romsize);
            } else {
                /* banks 40-7D, C0-FF */
                if ((b7 >= 0x70 && b7 <= 0x7D) && g.sram_present) {
                    if (off < 0x8000) { rp = wp = g.sram + (off & 0x7FFF); }
                    else rp = g.rom + mirror_addr(((b7 & 0x3F) << 15) | (off & 0x7FFF), g.romsize);
                } else {
                    rp = g.rom + mirror_addr(((b7 & 0x3F) << 15) | (off & 0x7FFF), g.romsize);
                }
            }
        }
        g.rpage[p] = rp; g.wpage[p] = wp;
    }
}

int snes_load(const u8 *rom, u32 size) {
    memset(&g, 0, sizeof g);
    g.rom = (u8 *)rom; g.romsize = size;
    g.sram_present = 0;
    return 1;
}

void snes_set_pad(int pad, u16 buttons) { if (pad >= 0 && pad < 4) g.joy[pad] = buttons; }

void snes_reset(void) {
    int i;
    memset(g.wram, 0x55, sizeof g.wram);
    g.nmitimen = 0; g.rdnmi = 0; g.timeup = 0; g.hvbjoy = 0; g.htime = 0x1FF; g.vtime = 0x1FF;
    g.memsel = 0; g.mclk = 0; g.line = 0; g.frame = 0; g.total_mclk = 0;
    g.dma_en = g.hdma_en = 0; g.hdma_active = 0; g.wmadd = 0;
    for (i = 0; i < 8; i++) { memset(&g.dma[i], 0xFF, sizeof g.dma[i]); g.dma[i].hdma_done = 1; }
    bus_init();
    ppu_init(); ppu_reset();
    apu_init(); apu_reset();
    cpu_reset();
}

/* ---------------- DMA ---------------- */
static const u8 dma_off[8][4] = { {0,0,0,0}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1}, {0,1,2,3}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1} };
static const u8 dma_len[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };

static u8 a_read(u32 a) { return cpu_bus_read(a); }
static void a_write(u32 a, u8 v) {
    u8 *p = g.wpage[(a >> 12) & 0xFFF];
    if (p) p[a & 0xFFF] = v; else if ((a & 0xFFFF) >= 0x2000 || 1) { /* B-bus <-> A-bus into I/O: ignore except legal regs */
        u32 o = a & 0xFFFF; u32 b = (a >> 16) & 0x7F;
        if (b < 0x40 && o >= 0x2000 && o < 0x8000) io_write(a, v);
    }
}

static void b_write(u8 reg, u8 v) { io_write(0x2100 | reg, v); }
static u8 b_read(u8 reg) { return io_read(0x2100 | reg); }

void dma_run_general(u8 mask) {
    int ch;
    g.mclk += 8;
    for (ch = 0; ch < 8; ch++) {
        dma_t *d = &g.dma[ch];
        u32 a, size; int mode, step, i, dir;
        if (!(mask & (1 << ch))) continue;
        g.mclk += 8;
        a = ((u32)d->abus_b << 16) | (d->abus_h << 8) | d->abus_l;
        size = (d->size_h << 8) | d->size_l; if (!size) size = 0x10000;
        mode = d->ctrl & 7; dir = d->ctrl & 0x80;
        step = (d->ctrl & 0x08) ? 0 : ((d->ctrl & 0x10) ? -1 : 1);
        i = 0;
        while (size--) {
            u8 reg = (u8)(d->dest + dma_off[mode][i & 3]);
            if (dir) { u8 v = b_read(reg); a_write(a, v); }
            else { u8 v = a_read(a); b_write(reg, v); }
            a = (a & 0xFF0000) | ((a + step) & 0xFFFF);
            i++;
            g.mclk += 8;
        }
        d->abus_l = (u8)a; d->abus_h = (u8)(a >> 8);
        d->size_l = d->size_h = 0;
    }
}

void dma_hdma_init(void) {
    int ch;
    g.hdma_active = 0;
    for (ch = 0; ch < 8; ch++) {
        dma_t *d = &g.dma[ch];
        if (!(g.hdma_en & (1 << ch))) continue;
        d->hdma_addr = ((u32)d->abus_b << 16) | (d->abus_h << 8) | d->abus_l;
        d->hdma_line = a_read(d->hdma_addr); d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
        d->hdma_done = (d->hdma_line == 0);
        if (!d->hdma_done) {
            if (d->ctrl & 0x40) {
                u8 lo = a_read(d->hdma_addr), hi; d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
                hi = a_read(d->hdma_addr); d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
                d->hdma_ind = ((u32)d->indbank << 16) | (hi << 8) | lo;
            }
            d->hdma_do = 1;
            g.hdma_active |= 1 << ch;
        }
        g.mclk += 8;
    }
}

void dma_hdma_line(void) {
    int ch;
    for (ch = 0; ch < 8; ch++) {
        dma_t *d = &g.dma[ch];
        if (!(g.hdma_active & (1 << ch))) continue;
        if (d->hdma_do) {
            int mode = d->ctrl & 7, n = dma_len[mode], i;
            for (i = 0; i < n; i++) {
                u8 reg = (u8)(d->dest + dma_off[mode][i]); u8 v;
                if (d->ctrl & 0x40) { v = a_read(d->hdma_ind); d->hdma_ind = (d->hdma_ind & 0xFF0000) | ((d->hdma_ind + 1) & 0xFFFF); }
                else { v = a_read(d->hdma_addr); d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF); }
                if (d->ctrl & 0x80) { u8 t = b_read(reg); a_write(d->hdma_ind, t); } else b_write(reg, v);
                g.mclk += 8;
            }
            g.mclk += 8;
        }
        d->hdma_line = (u8)((d->hdma_line & 0x80) | ((d->hdma_line - 1) & 0x7F));
        d->hdma_do = (d->hdma_line & 0x80) != 0;
        if ((d->hdma_line & 0x7F) == 0) {
            u8 nl = a_read(d->hdma_addr); d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
            d->hdma_line = nl;
            if (nl == 0) { g.hdma_active &= ~(1 << ch); continue; }
            if (d->ctrl & 0x40) {
                u8 lo = a_read(d->hdma_addr), hi; d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
                hi = a_read(d->hdma_addr); d->hdma_addr = (d->hdma_addr & 0xFF0000) | ((d->hdma_addr + 1) & 0xFFFF);
                d->hdma_ind = ((u32)d->indbank << 16) | (hi << 8) | lo;
            }
            d->hdma_do = 1;
        }
    }
}

/* ---------------- I/O ---------------- */
static void latch_counters(void) {
    g.ppu.hcount = (u16)((g.mclk / 4) & 0x1FF);
    g.ppu.vcount = (u16)g.line;
    g.ppu.stat78_latch = 1;
}

u8 io_read(u32 addr) {
    u32 o = addr & 0xFFFF; u8 v;
    if (o >= 0x2100 && o < 0x2140) return g.mdr = ppu_read(o & 0xFF) , g.mdr;
    if (o >= 0x2140 && o < 0x2180) return apu_port_read(o & 3);
    if (o == 0x2180) { v = g.wram[g.wmadd & 0x1FFFF]; g.wmadd = (g.wmadd + 1) & 0x1FFFF; return v; }
    if (o == 0x4016) { v = (u8)(g.joyser[0] & 1) | (g.mdr & 0xFC); g.joyser[0] = (g.joyser[0] >> 1) | 0x8000; return v; }
    if (o == 0x4017) { v = (u8)(g.joyser[1] & 1) | 0x1C | (g.mdr & 0xE0); g.joyser[1] = (g.joyser[1] >> 1) | 0x8000; return v; }
    if (o >= 0x4200 && o < 0x4220) {
        switch (o) {
        case 0x4210: v = (u8)((g.rdnmi & 0x80) | 0x02 | (g.mdr & 0x70)); g.rdnmi &= 0x7F; return v;
        case 0x4211: v = (u8)((g.timeup & 0x80) | (g.mdr & 0x7F)); g.timeup = 0; g.irq_line = 0; return v;
        case 0x4212: {
            int vb = g.line >= (g.overscan ? 240 : 225);
            int hb = (g.mclk < 4 * 4 || g.mclk >= 1096);
            return (u8)((vb ? 0x80 : 0) | (hb ? 0x40 : 0) | (g.hvbjoy & 1) | (g.mdr & 0x3E)); }
        case 0x4213: return g.wrio;
        case 0x4214: return (u8)g.rddiv;
        case 0x4215: return (u8)(g.rddiv >> 8);
        case 0x4216: return (u8)g.rdmpy;
        case 0x4217: return (u8)(g.rdmpy >> 8);
        case 0x4218: return (u8)g.joyauto[0];
        case 0x4219: return (u8)(g.joyauto[0] >> 8);
        case 0x421A: return (u8)g.joyauto[1];
        case 0x421B: return (u8)(g.joyauto[1] >> 8);
        case 0x421C: case 0x421D: case 0x421E: case 0x421F: return 0;
        }
        return g.mdr;
    }
    if (o >= 0x4300 && o < 0x4380) {
        dma_t *d = &g.dma[(o >> 4) & 7];
        switch (o & 0xF) {
        case 0: return d->ctrl; case 1: return d->dest; case 2: return d->abus_l; case 3: return d->abus_h; case 4: return d->abus_b;
        case 5: return d->size_l; case 6: return d->size_h; case 7: return d->indbank;
        case 8: return (u8)d->hdma_addr; case 9: return (u8)(d->hdma_addr >> 8); case 10: return d->hdma_line;
        default: return d->unused;
        }
    }
    return g.mdr;
}

void io_write(u32 addr, u8 v) {
    u32 o = addr & 0xFFFF;
    if (o >= 0x2100 && o < 0x2140) { ppu_write(o & 0xFF, v); return; }
    if (o >= 0x2140 && o < 0x2180) { apu_port_write(o & 3, v); return; }
    switch (o) {
    case 0x2180: g.wram[g.wmadd & 0x1FFFF] = v; g.wmadd = (g.wmadd + 1) & 0x1FFFF; return;
    case 0x2181: g.wmadd = (g.wmadd & 0x1FF00) | v; return;
    case 0x2182: g.wmadd = (g.wmadd & 0x100FF) | (v << 8); return;
    case 0x2183: g.wmadd = (g.wmadd & 0x0FFFF) | ((v & 1) << 16); return;
    case 0x4016:
        if ((g.joystrobe & 1) && !(v & 1)) { g.joyser[0] = g.joy[0]; g.joyser[1] = g.joy[1]; }
        g.joystrobe = v;
        if (v & 1) { g.joyser[0] = g.joy[0]; g.joyser[1] = g.joy[1]; }
        return;
    case 0x4200: {
        u8 old = g.nmitimen; g.nmitimen = v;
        if (!(v & 0x80)) g.nmi_pending = 0;
        else if (!(old & 0x80) && (g.rdnmi & 0x80)) g.nmi_pending = 1;   /* enabling NMI while the flag is still set */
        if ((v & 0x30) == 0) { g.irq_line = 0; g.timeup = 0; }
        return; }
    case 0x4201:
        if ((g.wrio & 0x80) && !(v & 0x80)) latch_counters();
        g.wrio = v; return;
    case 0x4202: g.wmpya = v; return;
    case 0x4203: g.wmpyb = v; g.rdmpy = (u16)(g.wmpya * v); g.rddiv = v; /* rddiv reset side effect */ return;
    case 0x4204: g.wrdivl = v; return;
    case 0x4205: g.wrdivh = v; return;
    case 0x4206: {
        u32 dividend = (g.wrdivh << 8) | g.wrdivl;
        if (v == 0) { g.rddiv = 0xFFFF; g.rdmpy = (u16)dividend; }
        else { g.rddiv = (u16)(dividend / v); g.rdmpy = (u16)(dividend % v); }
        return; }
    case 0x4207: g.htime = (g.htime & 0x100) | v; return;
    case 0x4208: g.htime = (g.htime & 0xFF) | ((v & 1) << 8); return;
    case 0x4209: g.vtime = (g.vtime & 0x100) | v; return;
    case 0x420A: g.vtime = (g.vtime & 0xFF) | ((v & 1) << 8); return;
    case 0x420B: if (v) dma_run_general(v); return;
    case 0x420C: g.hdma_en = v; if (!v) g.hdma_active = 0; return;
    case 0x420D: g.memsel = v; return;
    }
    if (o >= 0x4300 && o < 0x4380) {
        dma_t *d = &g.dma[(o >> 4) & 7];
        switch (o & 0xF) {
        case 0: d->ctrl = v; break; case 1: d->dest = v; break; case 2: d->abus_l = v; break; case 3: d->abus_h = v; break; case 4: d->abus_b = v; break;
        case 5: d->size_l = v; break; case 6: d->size_h = v; break; case 7: d->indbank = v; break;
        case 8: d->hdma_addr = (d->hdma_addr & 0xFFFF00) | v; break; case 9: d->hdma_addr = (d->hdma_addr & 0xFF00FF) | (v << 8); break;
        case 10: d->hdma_line = v; break; default: d->unused = v; break;
        }
    }
}

/* ---------------- scheduler ---------------- */
static void auto_joypad(void) {
    g.joyauto[0] = g.joy[0]; g.joyauto[1] = g.joy[1]; g.joyauto[2] = g.joy[2]; g.joyauto[3] = g.joy[3];
}

static void run_cpu_to(s32 limit) { cpu_run_until(limit); }

void snes_run_frame(void) {
    int vstart, line;
    g.overscan = (g.ppu.setini & 4) != 0;
    vstart = g.overscan ? 240 : 225;
    g.audio_count = 0;
    for (line = 0; line < 262; line++) {
        int irq_x = -1; int irq_mode = (g.nmitimen >> 4) & 3;
        g.line = line;
        g.total_mclk += 0;
        apu_run_to(g.total_mclk + g.mclk);
        if (line == 0) {
            g.rdnmi &= 0x7F; g.timeup = g.timeup;
            if (g.hdma_en) dma_hdma_init();
        }
        if (line == vstart) {
            g.rdnmi |= 0x80;
            if (g.nmitimen & 0x80) g.nmi_pending = 1;
            if (g.nmitimen & 1) { auto_joypad(); g.hvbjoy |= 1; }
        }
        if (line == vstart + 3) g.hvbjoy &= ~1;
        if (line < vstart && g.hdma_active) dma_hdma_line();

        if (irq_mode == 1) irq_x = g.htime * 4 + 14;
        else if (irq_mode == 2) { if (line == g.vtime) irq_x = 10; }
        else if (irq_mode == 3) { if (line == g.vtime) irq_x = g.htime * 4 + 14; }
        if (irq_x >= LINE_CLOCKS) irq_x = -1;

        if (irq_x >= 0 && g.mclk < irq_x) { run_cpu_to(irq_x); }
        if (irq_x >= 0 && g.mclk >= irq_x) {
            if (!(g.timeup & 0x80)) { g.timeup |= 0x80; g.irq_line = 1; }
        }
        if (g.mclk < RENDER_CLOCK) run_cpu_to(RENDER_CLOCK);
        if (line >= 1 && line < vstart && !g.skip_render) {
            if (g.prof_hook) { u64 t0 = g.prof_hook(); ppu_render_line(line); g.prof_ppu += g.prof_hook() - t0; }
            else ppu_render_line(line);
        }
        if (irq_x > RENDER_CLOCK && irq_x >= 0) { /* irq after render point already handled above */ }
        run_cpu_to(LINE_CLOCKS);
        g.mclk -= LINE_CLOCKS;
        g.total_mclk += LINE_CLOCKS;
    }
    g.frame++;
    apu_run_to(g.total_mclk + g.mclk);
}
