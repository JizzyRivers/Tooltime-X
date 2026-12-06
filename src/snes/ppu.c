/* ppu.c - SNES PPU: register file and a scanline renderer (modes 0-4 and 7, sprites, windows, colour math). */
#include "snes.h"
#include <string.h>

#define P g.ppu

void ppu_init(void) { memset(&g.ppu, 0, sizeof g.ppu); }
void ppu_reset(void) { P.inidisp = 0x8F; P.cg_flip = 0; }

static const u8 vinc[4] = { 1, 32, 128, 128 };

static u16 vram_word(u16 w) { w &= 0x7FFF; return (u16)(P.vram[w * 2] | (P.vram[w * 2 + 1] << 8)); }

static s16 sext13(s16 v) { return (s16)((v << 3) >> 3); }

u8 ppu_read(u32 r) {
    u8 v;
    switch (r) {
    case 0x34: P.mpy = (int)P.m7a * (s8)(P.m7b >> 8); return (u8)P.mpy;
    case 0x35: P.mpy = (int)P.m7a * (s8)(P.m7b >> 8); return (u8)(P.mpy >> 8);
    case 0x36: P.mpy = (int)P.m7a * (s8)(P.m7b >> 8); return (u8)(P.mpy >> 16);
    case 0x37: P.hcount = (u16)((g.mclk / 4) & 0x1FF); P.vcount = (u16)g.line; P.stat78_latch = 1; return g.mdr;
    case 0x38: {
        u16 a = P.oamadd_rot; v = (a & 0x200) ? P.oam[512 + (a & 0x1F)] : P.oam[a & 0x1FF];
        P.oamadd_rot = (a + 1) & 0x3FF; return v; }
    case 0x39: { u16 w = P.vmadd; v = (u8)P.vram_latch; if (!(P.vmain & 0x80)) { P.vram_latch = vram_word(w); P.vmadd = (u16)(w + vinc[P.vmain & 3]); } return v; }
    case 0x3A: { u16 w = P.vmadd; v = (u8)(P.vram_latch >> 8); if (P.vmain & 0x80) { P.vram_latch = vram_word(w); P.vmadd = (u16)(w + vinc[P.vmain & 3]); } return v; }
    case 0x3B: {
        v = P.cgram[(P.cgadd * 2 + (P.cg_flip ? 1 : 0)) & 0x1FF];
        if (P.cg_flip) P.cgadd++;
        P.cg_flip ^= 1; return v; }
    case 0x3C: { P.ophct_flip ^= 1; return P.ophct_flip ? (u8)P.hcount : (u8)(P.hcount >> 8) & 1; }
    case 0x3D: { P.opvct_flip ^= 1; return P.opvct_flip ? (u8)P.vcount : (u8)(P.vcount >> 8) & 1; }
    case 0x3E: return 0x01;
    case 0x3F: v = (u8)(0x03 | (P.stat78_latch ? 0x40 : 0)); P.stat78_latch = 0; P.ophct_flip = P.opvct_flip = 0; return v;
    }
    return g.mdr;
}

void ppu_write(u32 r, u8 v) {
    switch (r) {
    case 0x00: P.inidisp = v; break;
    case 0x01: P.obsel = v; break;
    case 0x02: P.oamadd = (u16)((P.oamadd & 0x100) | v); P.oamadd_rot = (u16)(P.oamadd << 1); break;
    case 0x03: P.oamadd = (u16)((P.oamadd & 0xFF) | ((v & 1) << 8)); P.oamadd_rot = (u16)(P.oamadd << 1); break;
    case 0x04: {
        u16 a = P.oamadd_rot;
        if (a & 0x200) P.oam[512 + (a & 0x1F)] = v;
        else if (!(a & 1)) P.oam_latch = v;
        else { P.oam[(a & 0x1FE)] = P.oam_latch; P.oam[(a & 0x1FE) + 1] = v; }
        P.oamadd_rot = (a + 1) & 0x3FF;
        break; }
    case 0x05: P.bgmode = v; break;
    case 0x06: P.mosaic = v; break;
    case 0x07: case 0x08: case 0x09: case 0x0A: P.bgsc[r - 7] = v; break;
    case 0x0B: P.bgnba[0] = v; break;
    case 0x0C: P.bgnba[1] = v; break;
    case 0x0D: case 0x0F: case 0x11: case 0x13: {
        int n = (r - 0x0D) >> 1;
        P.bghofs[n] = (u16)(((v << 8) | (P.bgofs_latch & 0xF8) | ((P.bghofs[n] >> 8) & 7)) & 0x3FF);
        P.bgofs_latch = v;
        if (n == 0) { P.m7hofs = sext13((s16)((v << 8) | P.m7latch)); P.m7latch = v; }
        break; }
    case 0x0E: case 0x10: case 0x12: case 0x14: {
        int n = (r - 0x0E) >> 1;
        P.bgvofs[n] = (u16)(((v << 8) | P.bgofs_latch) & 0x3FF);
        P.bgofs_latch = v;
        if (n == 0) { P.m7vofs = sext13((s16)((v << 8) | P.m7latch)); P.m7latch = v; }
        break; }
    case 0x15: P.vmain = v; break;
    case 0x16: P.vmadd = (u16)((P.vmadd & 0xFF00) | v); P.vram_latch = vram_word(P.vmadd); break;
    case 0x17: P.vmadd = (u16)((P.vmadd & 0x00FF) | (v << 8)); P.vram_latch = vram_word(P.vmadd); break;
    case 0x18: { u16 w = P.vmadd & 0x7FFF; P.vram[w * 2] = v; if (!(P.vmain & 0x80)) P.vmadd = (u16)(P.vmadd + vinc[P.vmain & 3]); break; }
    case 0x19: { u16 w = P.vmadd & 0x7FFF; P.vram[w * 2 + 1] = v; if (P.vmain & 0x80) P.vmadd = (u16)(P.vmadd + vinc[P.vmain & 3]); break; }
    case 0x1A: P.m7sel = v; break;
    case 0x1B: P.m7a = (s16)((v << 8) | P.m7latch); P.m7latch = v; break;
    case 0x1C: P.m7b = (s16)((v << 8) | P.m7latch); P.m7latch = v; break;
    case 0x1D: P.m7c = (s16)((v << 8) | P.m7latch); P.m7latch = v; break;
    case 0x1E: P.m7d = (s16)((v << 8) | P.m7latch); P.m7latch = v; break;
    case 0x1F: P.m7x = sext13((s16)((v << 8) | P.m7latch)); P.m7latch = v; break;
    case 0x20: P.m7y = sext13((s16)((v << 8) | P.m7latch)); P.m7latch = v; break;
    case 0x21: P.cgadd = v; P.cg_flip = 0; break;
    case 0x22:
        if (!P.cg_flip) P.cg_latch = v;
        else {
            P.cgram[P.cgadd * 2] = P.cg_latch; P.cgram[P.cgadd * 2 + 1] = v & 0x7F;
            P.cgc[P.cgadd] = (u16)(P.cg_latch | ((v & 0x7F) << 8));
            P.cgadd++;
        }
        P.cg_flip ^= 1; break;
    case 0x23: P.w12sel = v; break;
    case 0x24: P.w34sel = v; break;
    case 0x25: P.wobjsel = v; break;
    case 0x26: P.wh0 = v; break;
    case 0x27: P.wh1 = v; break;
    case 0x28: P.wh2 = v; break;
    case 0x29: P.wh3 = v; break;
    case 0x2A: P.wbglog = v; break;
    case 0x2B: P.wobjlog = v; break;
    case 0x2C: P.tm = v; break;
    case 0x2D: P.ts = v; break;
    case 0x2E: P.tmw = v; break;
    case 0x2F: P.tsw = v; break;
    case 0x30: P.cgwsel = v; break;
    case 0x31: P.cgadsub = v; break;
    case 0x32:
        if (v & 0x20) P.fixed_r = v & 0x1F;
        if (v & 0x40) P.fixed_g = v & 0x1F;
        if (v & 0x80) P.fixed_b = v & 0x1F;
        break;
    case 0x33: P.setini = v; break;
    }
}

/* ---------------------------------------------------------------- rendering */
static u16 bgpix[4][256];
static u16 objpix[256];
static u8 wmask[6][256];

static void render_bg(int n, int line, int bpp) {
    u16 *dst = bgpix[n];
    u8 sc = P.bgsc[n];
    u32 mapbase = (u32)(sc & 0xFC) << 9;
    u32 charbase = (u32)((P.bgnba[n >> 1] >> ((n & 1) * 4)) & 0xF) << 13;
    int big = (P.bgmode >> (4 + n)) & 1;
    int tilebytes = bpp * 8;
    int hofs = P.bghofs[n], y = line + P.bgvofs[n];
    int mode0 = (P.bgmode & 7) == 0;
    int cell, x0, c0 = hofs >> 3, s = hofs & 7;
    memset(dst, 0, 256 * sizeof(u16));
    for (cell = 0, x0 = -s; x0 < 256; cell++, x0 += 8) {
        int cx = c0 + cell, col, row, subx = 0, suby = 0, r, k;
        u32 ma, ta; u16 e; int tile, pal, pri, hf, vf;
        u8 p0, p1, p2 = 0, p3 = 0, p4 = 0, p5 = 0, p6 = 0, p7 = 0;
        if (big) { col = (cx >> 1) & 63; subx = cx & 1; row = (y >> 4) & 63; suby = (y >> 3) & 1; }
        else { col = cx & 63; row = (y >> 3) & 63; }
        ma = mapbase + (u32)(((row & 31) << 5) | (col & 31)) * 2;
        if ((sc & 1) && (col & 32)) ma += 0x800;
        if ((sc & 2) && (row & 32)) ma += (sc & 1) ? 0x1000 : 0x800;
        e = (u16)(P.vram[ma & 0xFFFF] | (P.vram[(ma + 1) & 0xFFFF] << 8));
        tile = e & 0x3FF; pal = (e >> 10) & 7; pri = (e >> 13) & 1; hf = (e & 0x4000) != 0; vf = (e & 0x8000) != 0;
        if (big) tile += (subx ^ hf) + ((suby ^ vf) << 4);
        r = y & 7; if (vf) r = 7 - r;
        ta = (charbase + (u32)(tile & 0x3FF) * tilebytes + r * 2) & 0xFFFF;
        p0 = P.vram[ta]; p1 = P.vram[(ta + 1) & 0xFFFF];
        if (bpp >= 4) { p2 = P.vram[(ta + 16) & 0xFFFF]; p3 = P.vram[(ta + 17) & 0xFFFF]; }
        if (bpp == 8) { p4 = P.vram[(ta + 32) & 0xFFFF]; p5 = P.vram[(ta + 33) & 0xFFFF]; p6 = P.vram[(ta + 48) & 0xFFFF]; p7 = P.vram[(ta + 49) & 0xFFFF]; }
        for (k = 0; k < 8; k++) {
            int x = x0 + k, bit = hf ? k : 7 - k, v;
            if (x < 0 || x > 255) continue;
            v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1);
            if (bpp >= 4) v |= (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3);
            if (bpp == 8) v |= (((p4 >> bit) & 1) << 4) | (((p5 >> bit) & 1) << 5) | (((p6 >> bit) & 1) << 6) | (((p7 >> bit) & 1) << 7);
            if (!v) continue;
            if (bpp == 2) v += pal * 4 + (mode0 ? n * 32 : 0);
            else if (bpp == 4) v += pal * 16;
            dst[x] = (u16)(0x8000 | (pri << 8) | v);
        }
    }
}

static void render_mode7(int line) {
    u16 *dst = bgpix[0];
    int x, yl = (P.m7sel & 2) ? 255 - line : line;
    int cx = P.m7x, cy = P.m7y;
    int xs = sext13((s16)(P.m7hofs - cx)), ys = sext13((s16)(P.m7vofs - cy));
    int x0 = ((P.m7a * xs) & ~63) + ((P.m7b * ys) & ~63) + ((P.m7b * yl) & ~63) + (cx << 8);
    int y0 = ((P.m7c * xs) & ~63) + ((P.m7d * ys) & ~63) + ((P.m7d * yl) & ~63) + (cy << 8);
    for (x = 0; x < 256; x++) {
        int sx = (P.m7sel & 1) ? 255 - x : x;
        int px = (x0 + P.m7a * sx) >> 8, py = (y0 + P.m7c * sx) >> 8, tile, v;
        dst[x] = 0;
        if ((px | py) & ~1023) {
            if (!(P.m7sel & 0x80)) { px &= 1023; py &= 1023; }
            else if (!(P.m7sel & 0x40)) continue;
            else { tile = 0; v = P.vram[tile * 128 + ((py & 7) * 16) + ((px & 7) * 2) + 1]; if (v) dst[x] = (u16)(0x8000 | v); continue; }
        }
        tile = P.vram[(((py >> 3) & 127) * 128 + ((px >> 3) & 127)) * 2];
        v = P.vram[(tile * 128 + (py & 7) * 16 + (px & 7) * 2 + 1) & 0xFFFF];
        if (v) dst[x] = (u16)(0x8000 | v);
    }
}

static const u8 spr_w[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {16,32}, {16,32} };
static const u8 spr_h[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {32,64}, {32,32} };

static void render_obj(int line) {
    int i, n = 0; int list[32];
    u32 base = (u32)(P.obsel & 7) << 14, second = base + (u32)(((P.obsel >> 3) & 3) + 1) * 0x2000;
    int szsel = P.obsel >> 5;
    memset(objpix, 0, sizeof objpix);
    for (i = 0; i < 128 && n < 32; i++) {
        u8 *o = &P.oam[i * 4]; int hi = (P.oam[512 + (i >> 2)] >> ((i & 3) * 2)) & 3;
        int w = spr_w[szsel][(hi >> 1) & 1], h = spr_h[szsel][(hi >> 1) & 1];
        int sx = o[0] | ((hi & 1) << 8); int dy = (line - 1 - o[1]) & 0xFF;
        if (sx >= 256) sx -= 512;
        if (dy >= h || sx + w <= 0 || sx >= 256) continue;
        list[n++] = i;
    }
    while (n--) {
        int idx = list[n]; u8 *o = &P.oam[idx * 4]; int hi = (P.oam[512 + (idx >> 2)] >> ((idx & 3) * 2)) & 3;
        int w = spr_w[szsel][(hi >> 1) & 1], h = spr_h[szsel][(hi >> 1) & 1];
        int sx = o[0] | ((hi & 1) << 8), dy = (line - 1 - o[1]) & 0xFF;
        int tile = o[2], attr = o[3];
        int hf = (attr & 0x40) != 0, vf = (attr & 0x80) != 0, pri = (attr >> 4) & 3, pal = (attr >> 1) & 7;
        int tw = w >> 3, tx;
        u32 tb = (attr & 1) ? second : base;
        if (sx >= 256) sx -= 512;
        if (vf) dy = h - 1 - dy;
        for (tx = 0; tx < tw; tx++) {
            int col = hf ? tw - 1 - tx : tx, k;
            int tn = ((((tile >> 4) + (dy >> 3)) & 0xF) << 4) | ((tile + col) & 0xF);
            u32 ta = (tb + (u32)tn * 32 + (dy & 7) * 2) & 0xFFFF;
            u8 p0 = P.vram[ta], p1 = P.vram[(ta + 1) & 0xFFFF], p2 = P.vram[(ta + 16) & 0xFFFF], p3 = P.vram[(ta + 17) & 0xFFFF];
            for (k = 0; k < 8; k++) {
                int x = sx + tx * 8 + k, bit = hf ? k : 7 - k, v;
                if (x < 0 || x > 255) continue;
                v = ((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) | (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3);
                if (!v) continue;
                objpix[x] = (u16)(0x8000 | (pri << 8) | ((pal >= 4) ? 0x1000 : 0) | (128 + pal * 16 + v));
            }
        }
    }
}

/* window masks: wmask[l][x] = 1 where the layer's window is "active" */
static void build_window(int l) {
    int sel, log, x; int w1, w2;
    u8 *m = wmask[l];
    switch (l) {
    case 0: sel = P.w12sel & 15; log = P.wbglog & 3; break;
    case 1: sel = P.w12sel >> 4; log = (P.wbglog >> 2) & 3; break;
    case 2: sel = P.w34sel & 15; log = (P.wbglog >> 4) & 3; break;
    case 3: sel = P.w34sel >> 4; log = (P.wbglog >> 6) & 3; break;
    case 4: sel = P.wobjsel & 15; log = P.wobjlog & 3; break;
    default: sel = P.wobjsel >> 4; log = (P.wobjlog >> 2) & 3; break;
    }
    w1 = (sel & 2) != 0; w2 = (sel & 8) != 0;
    for (x = 0; x < 256; x++) {
        int a = (x >= P.wh0 && x <= P.wh1) ^ ((sel & 1) != 0);
        int b = (x >= P.wh2 && x <= P.wh3) ^ ((sel & 4) != 0);
        int r;
        if (!w1 && !w2) r = 0;
        else if (w1 && !w2) r = a;
        else if (!w1 && w2) r = b;
        else switch (log) { case 0: r = a | b; break; case 1: r = a & b; break; case 2: r = a ^ b; break; default: r = !(a ^ b); break; }
        m[x] = (u8)r;
    }
}

/* priority lists: layer | (pri<<4); layer 4 = OBJ */
#define BG(n, p) ((n) | ((p) << 4))
#define OB(p) (4 | ((p) << 4))
static const u8 order0[] = { OB(3), BG(0,1), BG(1,1), OB(2), BG(0,0), BG(1,0), OB(1), BG(2,1), BG(3,1), OB(0), BG(2,0), BG(3,0), 0xFF };
static const u8 order1a[] = { BG(2,1), OB(3), BG(0,1), BG(1,1), OB(2), BG(0,0), BG(1,0), OB(1), OB(0), BG(2,0), 0xFF };
static const u8 order1b[] = { OB(3), BG(0,1), BG(1,1), OB(2), BG(0,0), BG(1,0), OB(1), BG(2,1), OB(0), BG(2,0), 0xFF };
static const u8 order2[] = { OB(3), BG(0,1), OB(2), BG(1,1), OB(1), BG(0,0), OB(0), BG(1,0), 0xFF };
static const u8 order6[] = { OB(3), BG(0,1), OB(2), OB(1), BG(0,0), OB(0), 0xFF };
static const u8 order7[] = { OB(3), OB(2), OB(1), BG(0,0), BG(0,1), OB(0), 0xFF };

/* find the top pixel of a screen; returns cgram index (or -1) and the layer in *layer, obj math flag in *objmath */
static int pick(const u8 *order, int x, int enable, int wenable, int *layer, int *objmath) {
    const u8 *o = order;
    for (; *o != 0xFF; o++) {
        int l = *o & 15, p = *o >> 4, v;
        if (!((enable >> l) & 1)) continue;
        if (l == 4) {
            v = objpix[x];
            if (!(v & 0x8000) || ((v >> 8) & 3) != p) continue;
        } else {
            v = bgpix[l][x];
            if (!(v & 0x8000) || ((v >> 8) & 1) != p) continue;
        }
        if (((wenable >> l) & 1) && wmask[l][x]) continue;
        *layer = l; *objmath = (l == 4) && (v & 0x1000);
        return v & 0xFF;
    }
    return -1;
}

static u32 rgb(u16 c, int bright) {
    int r = c & 31, gg = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r * bright / 15; gg = gg * bright / 15; b = b * bright / 15;
    return ((u32)((r << 3) | (r >> 2)) << 16) | ((u32)((gg << 3) | (gg >> 2)) << 8) | (u32)((b << 3) | (b >> 2));
}

void ppu_render_line(int line) {
    u32 *out = P.fb + (line - 1) * SNES_W;
    int mode = P.bgmode & 7, x, bright = P.inidisp & 15;
    const u8 *order;
    int en = (P.tm | P.ts) & 0x1F;
    int bpps[4], nbg;
    P.fb_lines = (g.overscan ? 239 : 224);
    if (P.inidisp & 0x80) { for (x = 0; x < 256; x++) out[x] = 0; return; }
    switch (mode) {
    case 0: order = order0; nbg = 4; bpps[0] = bpps[1] = bpps[2] = bpps[3] = 2; break;
    case 1: order = (P.bgmode & 8) ? order1a : order1b; nbg = 3; bpps[0] = 4; bpps[1] = 4; bpps[2] = 2; break;
    case 2: order = order2; nbg = 2; bpps[0] = 4; bpps[1] = 4; break;
    case 3: order = order2; nbg = 2; bpps[0] = 8; bpps[1] = 4; break;
    case 4: order = order2; nbg = 2; bpps[0] = 8; bpps[1] = 2; break;
    case 5: order = order2; nbg = 2; bpps[0] = 4; bpps[1] = 2; break;
    case 6: order = order6; nbg = 1; bpps[0] = 4; break;
    default: order = order7; nbg = 1; bpps[0] = 8; break;
    }
    if (mode == 7) { if (en & 1) render_mode7(line); }
    else { int n; for (n = 0; n < nbg; n++) if ((en >> n) & 1) render_bg(n, line, bpps[n]); }
    if (en & 0x10) render_obj(line); else memset(objpix, 0, sizeof objpix);
    { int l; for (l = 0; l < 6; l++) build_window(l); }

    for (x = 0; x < 256; x++) {
        int ml = 5, ol = 0, om = 0, idx; u16 main_c, sub_c; int sub_is_back = 1;
        int forceblack = 0, prevent = 0, colwin = wmask[5][x];
        idx = pick(order, x, P.tm & 0x1F, P.tmw & 0x1F, &ml, &om);
        if (idx < 0) { main_c = P.cgc[0]; ml = 5; om = 0; }
        else main_c = P.cgc[idx];
        {   int cl = (P.cgwsel >> 6) & 3, pv = (P.cgwsel >> 4) & 3;
            forceblack = cl == 3 || (cl == 1 && !colwin) || (cl == 2 && colwin);
            prevent = pv == 3 || (pv == 1 && !colwin) || (pv == 2 && colwin); }
        if (forceblack) main_c = 0;
        if (!prevent && (P.cgadsub & 0x3F) && ((P.cgadsub >> ml) & 1) && (ml != 4 || om)) {
            int r, gg, b, r2, g2, b2, half;
            if (P.cgwsel & 2) {
                int sl = 5, so = 0, sidx = pick(order, x, P.ts & 0x1F, P.tsw & 0x1F, &sl, &so);
                if (sidx >= 0) { sub_c = P.cgc[sidx]; sub_is_back = 0; }
                else { sub_c = (u16)(P.fixed_r | (P.fixed_g << 5) | (P.fixed_b << 10)); }
            } else sub_c = (u16)(P.fixed_r | (P.fixed_g << 5) | (P.fixed_b << 10));
            r = main_c & 31; gg = (main_c >> 5) & 31; b = (main_c >> 10) & 31;
            r2 = sub_c & 31; g2 = (sub_c >> 5) & 31; b2 = (sub_c >> 10) & 31;
            half = (P.cgadsub & 0x40) && !((P.cgwsel & 2) && sub_is_back) && !forceblack;
            if (P.cgadsub & 0x80) { r -= r2; gg -= g2; b -= b2; if (r < 0) r = 0; if (gg < 0) gg = 0; if (b < 0) b = 0; }
            else { r += r2; gg += g2; b += b2; }
            if (half) { r >>= 1; gg >>= 1; b >>= 1; }
            if (r > 31) r = 31; if (gg > 31) gg = 31; if (b > 31) b = 31;
            main_c = (u16)(r | (gg << 5) | (b << 10));
        }
        out[x] = rgb(main_c, bright);
    }
}
