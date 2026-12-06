/* ppu.c - SNES PPU: register file and a scanline renderer (modes 0-4 and 7, sprites, windows, colour math). */
#include "snes.h"
#include <string.h>

#define P g.ppu
#define PT0 u64 _pt = g.prof_hook ? g.prof_hook() : 0
#define PT1(i) do { if (g.prof_hook) { u64 _n = g.prof_hook(); g.prof_sec[i] += _n - _pt; _pt = _n; } } while (0)

void ppu_init(void) { memset(&g.ppu, 0, sizeof g.ppu); g.ppu.lbright = 0xFF; g.ppu.pal_dirty = 1; }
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
        P.bghofs[n] = (u16)(((v << 8) | (P.bgofs_latch & 0xF8) | ((P.bghofs[n] >> 8) & 7)) & 0x7FF);   /* keep bit 10: it feeds the next write's low 3 bits */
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
            P.cgc[P.cgadd] = (u16)(P.cg_latch | ((v & 0x7F) << 8)); P.pal_dirty = 1;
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

static u32 spread4[256];
static int spread_ready;
static int bg_any[4], obj_any;
static u8 bg_pri[4][2], obj_pri[4];                     /* which priorities actually have pixels this line */

static void spread_init(void) {
    int b, i;
    for (b = 0; b < 256; b++) { u32 v = 0; for (i = 0; i < 8; i++) if ((b >> i) & 1) v |= 1u << (i * 4); spread4[b] = v; }
    spread_ready = 1;
}

static void render_bg(int n, int line, int bpp) {
    u16 *dst = bgpix[n];
    u8 sc = P.bgsc[n];
    u32 mapbase = (u32)(sc & 0xFC) << 9;
    u32 charbase = (u32)((P.bgnba[n >> 1] >> ((n & 1) * 4)) & 0xF) << 13;
    int big = (P.bgmode >> (4 + n)) & 1;
    int tilebytes = bpp * 8;
    int hofs = P.bghofs[n] & 0x3FF, y = line + P.bgvofs[n];
    int mode0 = (P.bgmode & 7) == 0;
    int cell, x0, c0 = hofs >> 3, s = hofs & 7, any = 0;
    memset(dst, 0, 256 * sizeof(u16));
    bg_pri[n][0] = bg_pri[n][1] = 0;
    for (cell = 0, x0 = -s; x0 < 256; cell++, x0 += 8) {
        int cx = c0 + cell, col, row, subx = 0, suby = 0, r, k, kfrom, kto;
        u32 ma, ta, word, hi = 0; u16 e, basev; int tile, pal, pri, hf, vf;
        const u8 *vr = P.vram;
        if (big) { col = (cx >> 1) & 63; subx = cx & 1; row = (y >> 4) & 63; suby = (y >> 3) & 1; }
        else { col = cx & 63; row = (y >> 3) & 63; }
        ma = mapbase + (u32)(((row & 31) << 5) | (col & 31)) * 2;
        if ((sc & 1) && (col & 32)) ma += 0x800;
        if ((sc & 2) && (row & 32)) ma += (sc & 1) ? 0x1000 : 0x800;
        e = (u16)(vr[ma & 0xFFFF] | (vr[(ma + 1) & 0xFFFF] << 8));
        tile = e & 0x3FF; pal = (e >> 10) & 7; pri = (e >> 13) & 1; hf = (e & 0x4000) != 0; vf = (e & 0x8000) != 0;
        if (big) tile += (subx ^ hf) + ((suby ^ vf) << 4);
        r = y & 7; if (vf) r = 7 - r;
        ta = (charbase + (u32)(tile & 0x3FF) * tilebytes + r * 2) & 0xFFFF;
        word = spread4[vr[ta]] | (spread4[vr[(ta + 1) & 0xFFFF]] << 1);
        if (bpp >= 4) word |= (spread4[vr[(ta + 16) & 0xFFFF]] << 2) | (spread4[vr[(ta + 17) & 0xFFFF]] << 3);
        if (bpp == 8) hi = spread4[vr[(ta + 32) & 0xFFFF]] | (spread4[vr[(ta + 33) & 0xFFFF]] << 1) | (spread4[vr[(ta + 48) & 0xFFFF]] << 2) | (spread4[vr[(ta + 49) & 0xFFFF]] << 3);
        if (!(word | hi)) continue;                                  /* fully transparent row of a tile */
        basev = (u16)(0x8000 | (pri << 8) | (bpp == 2 ? pal * 4 + (mode0 ? n * 32 : 0) : bpp == 4 ? pal * 16 : 0));
        any = 1; bg_pri[n][pri] = 1;
        if (x0 >= 0 && x0 <= 248) {                                   /* whole cell on screen: 8 branchless stores */
            u16 *d = dst + x0;
#define PX(i, sh) { int v = (int)(((word >> (sh)) & 15) | (((hi >> (sh)) & 15) << 4)); d[i] = (u16)((basev + v) & (0 - (v != 0))); }
            if (!hf) { PX(0, 28) PX(1, 24) PX(2, 20) PX(3, 16) PX(4, 12) PX(5, 8) PX(6, 4) PX(7, 0) }
            else     { PX(0, 0) PX(1, 4) PX(2, 8) PX(3, 12) PX(4, 16) PX(5, 20) PX(6, 24) PX(7, 28) }
#undef PX
            continue;
        }
        kfrom = x0 < 0 ? -x0 : 0; kto = x0 > 248 ? 256 - x0 : 8;
        for (k = kfrom; k < kto; k++) {
            int nib = (hf ? k : 7 - k) * 4, v = (word >> nib) & 15;
            if (hi) v |= ((hi >> nib) & 15) << 4;
            if (v) dst[x0 + k] = (u16)(basev + v);
        }
    }
    bg_any[n] = any;
}

static void render_mode7(int line) {
    u16 *dst = bgpix[0];
    bg_pri[0][0] = bg_pri[0][1] = 0;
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
        if (v) { dst[x] = (u16)(0x8000 | v); bg_any[0] = 1; bg_pri[0][0] = 1; }
    }
}

static const u8 spr_w[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {16,32}, {16,32} };
static const u8 spr_h[8][2] = { {8,16}, {8,32}, {8,64}, {16,32}, {16,64}, {32,64}, {32,64}, {32,32} };

static int spr_x[128], spr_wd[128], spr_ht[128]; static u8 spr_y[128]; static int oam_parsed;
static void parse_oam(void) {
    int i, szsel = P.obsel >> 5;
    for (i = 0; i < 128; i++) {
        const u8 *o = &P.oam[i * 4]; int hi = (P.oam[512 + (i >> 2)] >> ((i & 3) * 2)) & 3, big = (hi >> 1) & 1, sx = o[0] | ((hi & 1) << 8);
        if (sx >= 256) sx -= 512;
        spr_x[i] = sx; spr_y[i] = o[1]; spr_wd[i] = spr_w[szsel][big]; spr_ht[i] = spr_h[szsel][big];
    }
    oam_parsed = 1;
}

static void render_obj(int line) {
    int i, n = 0; int list[32];
    u32 base = (u32)(P.obsel & 7) << 14, second = base + (u32)(((P.obsel >> 3) & 3) + 1) * 0x2000;
    int szsel = P.obsel >> 5;
    memset(objpix, 0, sizeof objpix); obj_any = 0; obj_pri[0] = obj_pri[1] = obj_pri[2] = obj_pri[3] = 0;
    if (line == 1 || !oam_parsed) parse_oam();
    for (i = 0; i < 128 && n < 32; i++) {
        int sx = spr_x[i], sw = spr_wd[i], dy = (line - 1 - spr_y[i]) & 0xFF;
        if (dy >= spr_ht[i] || sx + sw <= 0 || sx >= 256) continue;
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
            u32 word = spread4[P.vram[ta]] | (spread4[P.vram[(ta + 1) & 0xFFFF]] << 1) | (spread4[P.vram[(ta + 16) & 0xFFFF]] << 2) | (spread4[P.vram[(ta + 17) & 0xFFFF]] << 3);
            u16 basev = (u16)(0x8000 | (pri << 8) | ((pal >= 4) ? 0x1000 : 0) | (128 + pal * 16));
            if (!word) continue;
            for (k = 0; k < 8; k++) {
                int x = sx + tx * 8 + k, v;
                if (x < 0 || x > 255) continue;
                v = (word >> ((hf ? k : 7 - k) * 4)) & 15;
                if (v) { objpix[x] = (u16)(basev + v); obj_any = 1; obj_pri[pri] = 1; }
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

/* paint one screen (main or sub) back to front into idx[] / lay[] / om[] */
static void compose(const u8 *order, int enable, int wen, u8 *idx, u8 *lay, u8 *om) {
    int cnt = 0, e, x;
    while (order[cnt] != 0xFF) cnt++;
    memset(idx, 0, 256); memset(lay, 5, 256); memset(om, 0, 256);
    for (e = cnt - 1; e >= 0; e--) {
        int l = order[e] & 15, p = order[e] >> 4, w = (wen >> l) & 1;
        const u8 *wm = wmask[l];
        if (!((enable >> l) & 1)) continue;
        if (l == 4) {
            if (!obj_any || !obj_pri[p]) continue;
            for (x = 0; x < 256; x++) {
                int v = objpix[x];
                if ((v & 0x8000) && ((v >> 8) & 3) == p && !(w && wm[x])) { idx[x] = (u8)v; lay[x] = 4; om[x] = (u8)((v >> 12) & 1); }
            }
        } else {
            const u16 *bp = bgpix[l];
            if (!bg_any[l] || !bg_pri[l][p]) continue;
            for (x = 0; x < 256; x++) {
                int v = bp[x];
                if ((v & 0x8000) && ((v >> 8) & 1) == p && !(w && wm[x])) { idx[x] = (u8)v; lay[x] = (u8)l; om[x] = 0; }
            }
        }
    }
}

static u8 c_idx[256], c_lay[256], c_om[256], s_idx[256], s_lay[256], s_om[256];
static u8 lut_c[32];

void ppu_render_line(int line) {
    u32 *out = P.fb + (line - 1) * SNES_W;
    int mode = P.bgmode & 7, x, bright = P.inidisp & 15, n;
    const u8 *order;
    int en = (P.tm | P.ts) & 0x1F;
    int bpps[4], nbg;
    int clipmode = (P.cgwsel >> 6) & 3, prevmode = (P.cgwsel >> 4) & 3, mathl = P.cgadsub & 0x3F;
    if (!spread_ready) spread_init();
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
    for (n = 0; n < 4; n++) bg_any[n] = 0;
    PT0;
    if (mode == 7) { if (en & 1) render_mode7(line); }
    else for (n = 0; n < nbg; n++) if ((en >> n) & 1) render_bg(n, line, bpps[n]);
    PT1(0);
    if (en & 0x10) render_obj(line); else { obj_any = 0; obj_pri[0] = obj_pri[1] = obj_pri[2] = obj_pri[3] = 0; }
    PT1(1);
    {   /* window masks only for layers that use them */
        int need = (P.tmw | P.tsw) & 0x1F, l;
        if (clipmode || prevmode) need |= 0x20;
        for (l = 0; l < 6; l++) if ((need >> l) & 1) build_window(l);
    }
    /* palette -> output colours, rebuilt only when cgram or brightness changed */
    if (P.pal_dirty || P.lbright != bright) {
        int i;
        for (i = 0; i < 32; i++) lut_c[i] = (u8)(((i * bright / 15) << 3) | ((i * bright / 15) >> 2));
        for (i = 0; i < 256; i++) { u16 c = P.cgc[i]; P.lpal[i] = ((u32)lut_c[c & 31] << 16) | ((u32)lut_c[(c >> 5) & 31] << 8) | lut_c[(c >> 10) & 31]; }
        P.pal_dirty = 0; P.lbright = (u8)bright;
    }
    compose(order, P.tm & 0x1F, P.tmw & 0x1F, c_idx, c_lay, c_om);
    PT1(2);
    if (!mathl && !clipmode) {                                   /* fast path: no colour math at all */
        for (x = 0; x < 256; x++) out[x] = P.lpal[c_idx[x]];
        PT1(3);
        return;
    }
    if (!clipmode && !prevmode) {
        /* does any pixel on this line actually sit on a layer with math enabled? (objects only when palette 4-7) */
        int any = 0;
        for (x = 0; x < 256; x++) { int ml = c_lay[x]; if (((mathl >> ml) & 1) && (ml != 4 || c_om[x])) { any = 1; break; } }
        if (!any) { for (x = 0; x < 256; x++) out[x] = P.lpal[c_idx[x]]; PT1(3); return; }
    }
    if (P.cgwsel & 2) compose(order, P.ts & 0x1F, P.tsw & 0x1F, s_idx, s_lay, s_om);
    {
        u16 fixed = (u16)(P.fixed_r | (P.fixed_g << 5) | (P.fixed_b << 10));
        int sub_mode = (P.cgwsel & 2) != 0, subtract = (P.cgadsub & 0x80) != 0, halfbit = (P.cgadsub & 0x40) != 0;
        u32 efixed = (u32)(fixed & 0x1F) | ((u32)(fixed & 0x3E0) << 3) | ((u32)(fixed & 0x7C00) << 6);
        for (x = 0; x < 256; x++) {
            int ml = c_lay[x], colwin = wmask[5][x], forceblack = 0, prevent = 0;
            u16 main_c;
            if (clipmode || prevmode) {
                forceblack = clipmode == 3 || (clipmode == 1 && !colwin) || (clipmode == 2 && colwin);
                prevent = prevmode == 3 || (prevmode == 1 && !colwin) || (prevmode == 2 && colwin);
            }
            if (!forceblack && (prevent || !((mathl >> ml) & 1) || (ml == 4 && !c_om[x]))) { out[x] = P.lpal[c_idx[x]]; continue; }   /* untouched pixel */
            main_c = forceblack ? 0 : P.cgc[c_idx[x]];
            if (!prevent && ((mathl >> ml) & 1) && (ml != 4 || c_om[x])) {
                /* packed 5:5:5 -> fields at bits 0, 8, 16 so one add/sub does all three channels */
                u32 ea = (u32)(main_c & 0x1F) | ((u32)(main_c & 0x3E0) << 3) | ((u32)(main_c & 0x7C00) << 6), eb = efixed, res;
                int sub_is_back = 1;
                if (sub_mode && s_lay[x] != 5) { u16 sc = P.cgc[s_idx[x]]; eb = (u32)(sc & 0x1F) | ((u32)(sc & 0x3E0) << 3) | ((u32)(sc & 0x7C00) << 6); sub_is_back = 0; }
                if (subtract) {
                    u32 d = (ea | 0x202020u) - eb, m = (~d >> 5) & 0x010101u;           /* field underflowed where bit 5 is clear */
                    res = (d & 0x1F1F1Fu) & ~(m * 0x1Fu);
                } else {
                    u32 sm = ea + eb, m = (sm >> 5) & 0x010101u;                          /* field overflowed where bit 5 is set */
                    res = (sm & 0x1F1F1Fu) | (m * 0x1Fu);
                }
                if (halfbit && !(sub_mode && sub_is_back) && !forceblack) res = (res >> 1) & 0x0F0F0Fu;
                out[x] = ((u32)lut_c[res & 31] << 16) | ((u32)lut_c[(res >> 8) & 31] << 8) | lut_c[(res >> 16) & 31];
                /* fields were R at bit 0, G at 8, B at 16: swap into 0xRRGGBB above */
                continue;
            }
            out[x] = ((u32)lut_c[main_c & 31] << 16) | ((u32)lut_c[(main_c >> 5) & 31] << 8) | lut_c[(main_c >> 10) & 31];
        }
    }
    PT1(3);
}
