/* cpu.c - 65816 interpreter with per-access master-clock accounting. */
#include "snes.h"

#define C g.cpu
#define F_C 0x01
#define F_Z 0x02
#define F_I 0x04
#define F_D 0x08
#define F_X 0x10
#define F_M 0x20
#define F_V 0x40
#define F_N 0x80

static int speed_of(u32 a) {
    u32 b = a >> 16, o = a & 0xFFFF;
    if (b & 0x40) return ((b & 0x80) && (g.memsel & 1)) ? 6 : 8;
    if (o < 0x2000) return 8;
    if (o < 0x4000) return 6;
    if (o < 0x4200) return 12;
    if (o < 0x6000) return 6;
    if (o < 0x8000) return 8;
    return ((b & 0x80) && (g.memsel & 1)) ? 6 : 8;
}

u8 cpu_bus_read(u32 a) {
    u8 *p = g.rpage[a >> 12];
    if (p) return p[a & 0xFFF];
    return io_read(a);
}

static inline u8 rd(u32 a) {
    u8 *p;
    a &= 0xFFFFFF;
    g.mclk += speed_of(a);
    p = g.rpage[a >> 12];
    if (p) return g.mdr = p[a & 0xFFF];
    return g.mdr = io_read(a);
}
static inline void wr(u32 a, u8 v) {
    u8 *p;
    a &= 0xFFFFFF;
    g.mclk += speed_of(a);
    g.mdr = v;
    p = g.wpage[a >> 12];
    if (p) { p[a & 0xFFF] = v; return; }
    io_write(a, v);
}
static inline void idle(void) { g.mclk += 6; }
static inline void idle2(void) { g.mclk += 2; }

static inline u8 fetch(void) { u8 v = rd(((u32)C.pb << 16) | C.pc); C.pc++; return v; }
static inline u16 fetch16(void) { u16 lo = fetch(); return lo | (u16)(fetch() << 8); }

static inline u16 rd16(u32 a) { u16 lo = rd(a); return lo | (u16)(rd(a + 1) << 8); }
static inline u16 rd16w(u32 a) { u16 lo = rd(a); return lo | (u16)(rd((a & 0xFF0000) | ((a + 1) & 0xFFFF)) << 8); }
static inline void wr16(u32 a, u16 v) { wr(a, (u8)v); wr(a + 1, (u8)(v >> 8)); }
static inline void wr16w(u32 a, u16 v) { wr(a, (u8)v); wr((a & 0xFF0000) | ((a + 1) & 0xFFFF), (u8)(v >> 8)); }

static inline void push8(u8 v) {
    wr(C.s, v);
    C.s--;
    if (C.e) C.s = 0x100 | (C.s & 0xFF);
}
static inline u8 pull8(void) {
    C.s++;
    if (C.e) C.s = 0x100 | (C.s & 0xFF);
    return rd(C.s);
}
static inline void push16(u16 v) { push8(v >> 8); push8((u8)v); }
static inline u16 pull16(void) { u16 lo = pull8(); return lo | (u16)(pull8() << 8); }

#define M8 (C.p & F_M)
#define X8 (C.p & F_X)

static void setp(u8 v) {
    if (C.e) v |= 0x30;
    C.p = v;
    if (C.p & F_X) { C.x &= 0xFF; C.y &= 0xFF; }
}

static inline void nz8(u8 v) { C.p = (C.p & ~(F_N | F_Z)) | (v & 0x80) | (v == 0 ? F_Z : 0); }
static inline void nz16(u16 v) { C.p = (C.p & ~(F_N | F_Z)) | ((v >> 8) & 0x80) | (v == 0 ? F_Z : 0); }

/* ---------------- addressing ---------------- */
enum { M_IDX, M_SR, M_DP, M_ILD, M_IMM, M_ABS, M_LNG, M_IDY, M_IDP, M_SRY, M_DPX, M_ILY, M_ABY, M_ABX, M_LNX, M_DPY };

static inline u32 dpidx(u8 o, u16 idx) {
    if (C.e && !(C.d & 0xFF)) return (C.d & 0xFF00) | ((o + idx) & 0xFF);
    return (u16)(C.d + o + idx);
}

static u32 ea(int m, int w) {
    u32 a, t, b; u8 o; u16 p;
    switch (m) {
    case M_DP: o = fetch(); if (C.d & 0xFF) idle(); return (u16)(C.d + o);
    case M_DPX: o = fetch(); if (C.d & 0xFF) idle(); idle(); return dpidx(o, C.x);
    case M_DPY: o = fetch(); if (C.d & 0xFF) idle(); idle(); return dpidx(o, C.y);
    case M_ABS: return ((u32)C.db << 16) + fetch16();
    case M_ABX: t = ((u32)C.db << 16) + fetch16(); a = (t + C.x) & 0xFFFFFF; if (w || !X8 || ((t ^ a) & 0xFF00)) idle(); return a;
    case M_ABY: t = ((u32)C.db << 16) + fetch16(); a = (t + C.y) & 0xFFFFFF; if (w || !X8 || ((t ^ a) & 0xFF00)) idle(); return a;
    case M_LNG: p = fetch16(); b = fetch(); return (b << 16) | p;
    case M_LNX: p = fetch16(); b = fetch(); return ((b << 16) + p + C.x) & 0xFFFFFF;
    case M_IDP: o = fetch(); if (C.d & 0xFF) idle(); p = rd16w((u16)(C.d + o)); return ((u32)C.db << 16) | p;
    case M_IDX: o = fetch(); if (C.d & 0xFF) idle(); idle(); p = rd16w(dpidx(o, C.x)); return ((u32)C.db << 16) | p;
    case M_IDY:
        o = fetch(); if (C.d & 0xFF) idle(); p = rd16w((u16)(C.d + o));
        t = ((u32)C.db << 16) + p; a = (t + C.y) & 0xFFFFFF;
        if (w || !X8 || ((t ^ a) & 0xFF00)) idle();
        return a;
    case M_ILD: o = fetch(); if (C.d & 0xFF) idle(); p = rd16w((u16)(C.d + o)); b = rd((u16)(C.d + o + 2)); return (b << 16) | p;
    case M_ILY: o = fetch(); if (C.d & 0xFF) idle(); p = rd16w((u16)(C.d + o)); b = rd((u16)(C.d + o + 2)); return ((b << 16) + p + C.y) & 0xFFFFFF;
    case M_SR: o = fetch(); idle(); return (u16)(C.s + o);
    case M_SRY: o = fetch(); idle(); p = rd16w((u16)(C.s + o)); idle(); return (((u32)C.db << 16) + p + C.y) & 0xFFFFFF;
    }
    return 0;
}
static inline int wrapmode(int m) { return m == M_DP || m == M_DPX || m == M_DPY || m == M_SR; }

/* ---------------- arithmetic ---------------- */
static u16 do_adc(u16 a, u16 d, int bits) {
    u32 carry = C.p & F_C, r = 0; u32 sign = bits == 8 ? 0x80 : 0x8000; u32 mask = bits == 8 ? 0xFF : 0xFFFF;
    if (C.p & F_D) {
        int i, nibs = bits / 4; u32 pre = 0;
        for (i = 0; i < nibs; i++) {
            u32 sh = i * 4, t = ((a >> sh) & 0xF) + ((d >> sh) & 0xF) + carry;
            if (i == nibs - 1) pre = r | (t << sh);
            if (t > 9) t += 6;
            carry = t > 0xF;
            r |= (t & 0xF) << sh;
        }
        C.p = (C.p & ~(F_V)) | ((~(a ^ d) & (a ^ pre) & sign) ? F_V : 0);
    } else {
        r = (u32)a + d + carry;
        C.p = (C.p & ~F_V) | ((~(a ^ d) & (a ^ r) & sign) ? F_V : 0);
        carry = r > mask;
    }
    C.p = (C.p & ~F_C) | (carry ? F_C : 0);
    return (u16)(r & mask);
}
static u16 do_sbc(u16 a, u16 d, int bits) {
    u32 carry = C.p & F_C, r = 0; u32 sign = bits == 8 ? 0x80 : 0x8000; u32 mask = bits == 8 ? 0xFF : 0xFFFF;
    d = (~d) & mask;
    if (C.p & F_D) {
        int i, nibs = bits / 4; u32 pre = 0;
        for (i = 0; i < nibs; i++) {
            u32 sh = i * 4, t = ((a >> sh) & 0xF) + ((d >> sh) & 0xF) + carry;
            if (i == nibs - 1) pre = r | (t << sh);
            if (t <= 0xF) t -= 6;
            carry = t > 0xF;
            r |= (t & 0xF) << sh;
        }
        C.p = (C.p & ~(F_V)) | ((~(a ^ d) & (a ^ pre) & sign) ? F_V : 0);
    } else {
        r = (u32)a + d + carry;
        C.p = (C.p & ~F_V) | ((~(a ^ d) & (a ^ r) & sign) ? F_V : 0);
        carry = r > mask;
    }
    C.p = (C.p & ~F_C) | (carry ? F_C : 0);
    return (u16)(r & mask);
}
static void do_cmp(u16 a, u16 d, int bits) {
    u32 r = (u32)a - d; u32 mask = bits == 8 ? 0xFF : 0xFFFF;
    C.p = (C.p & ~F_C) | ((a >= d) ? F_C : 0);
    if (bits == 8) nz8((u8)r); else nz16((u16)(r & mask));
}

/* shift/rotate/inc/dec on a value; kind 0 ASL 1 ROL 2 LSR 3 ROR 4 DEC 5 INC */
static u16 do_rmw(int kind, u16 v, int bits) {
    u32 top = bits == 8 ? 0x80 : 0x8000, mask = bits == 8 ? 0xFF : 0xFFFF; u32 c = C.p & F_C, r;
    switch (kind) {
    case 0: C.p = (C.p & ~F_C) | ((v & top) ? F_C : 0); r = (v << 1) & mask; break;
    case 1: C.p = (C.p & ~F_C) | ((v & top) ? F_C : 0); r = ((v << 1) | c) & mask; break;
    case 2: C.p = (C.p & ~F_C) | (v & 1); r = v >> 1; break;
    case 3: C.p = (C.p & ~F_C) | (v & 1); r = (v >> 1) | (c ? top : 0); break;
    case 4: r = (v - 1) & mask; break;
    default: r = (v + 1) & mask; break;
    }
    if (bits == 8) nz8((u8)r); else nz16((u16)r);
    return (u16)r;
}

static void alu_op(int fam, u16 v, int w16) {
    u16 a;
    int bits = w16 ? 16 : 8;
    switch (fam) {
    case 0: a = w16 ? (C.a | v) : (u16)((C.a & 0xFF00) | ((C.a | v) & 0xFF)); if (w16) { C.a = a; nz16(a); } else { C.a = a; nz8((u8)a); } break;
    case 1: if (w16) { C.a &= v; nz16(C.a); } else { C.a = (C.a & 0xFF00) | ((C.a & v) & 0xFF); nz8((u8)C.a); } break;
    case 2: if (w16) { C.a ^= v; nz16(C.a); } else { C.a = (C.a & 0xFF00) | ((C.a ^ v) & 0xFF); nz8((u8)C.a); } break;
    case 3: a = do_adc(w16 ? C.a : (C.a & 0xFF), v, bits); if (w16) { C.a = a; nz16(a); } else { C.a = (C.a & 0xFF00) | a; nz8((u8)a); } break;
    case 5: if (w16) { C.a = v; nz16(v); } else { C.a = (C.a & 0xFF00) | (v & 0xFF); nz8((u8)v); } break;
    case 6: do_cmp(w16 ? C.a : (C.a & 0xFF), v, bits); break;
    case 7: a = do_sbc(w16 ? C.a : (C.a & 0xFF), v, bits); if (w16) { C.a = a; nz16(a); } else { C.a = (C.a & 0xFF00) | a; nz8((u8)a); } break;
    }
}

static const u8 alu_mode[32] = {
    0, M_IDX, 0, M_SR, 0, M_DP, 0, M_ILD, 0, M_IMM, 0, 0, 0, M_ABS, 0, M_LNG,
    0, M_IDY, M_IDP, M_SRY, 0, M_DPX, 0, M_ILY, 0, M_ABY, 0, 0, 0, M_ABX, 0, M_LNX };

/* ---------------- interrupts ---------------- */
static void interrupt(u16 vec_n, u16 vec_e, int brk) {
    if (C.e) {
        push16(C.pc);
        push8((C.p & ~0x10) | (brk ? 0x10 : 0));
    } else {
        push8(C.pb); push16(C.pc); push8(C.p);
    }
    C.p |= F_I; C.p &= ~F_D;
    C.pb = 0;
    C.pc = rd16(C.e ? vec_e : vec_n);
}

void cpu_reset(void) {
    C.a = C.x = C.y = 0; C.s = 0x01FF; C.d = 0; C.db = C.pb = 0;
    C.p = 0x34; C.e = 1; C.stp = C.wai = 0;
    g.nmi_pending = 0; g.irq_line = 0;
    C.pc = (u16)(cpu_bus_read(0xFFFC) | (cpu_bus_read(0xFFFD) << 8));
}

static void branch(int cond) {
    s8 rel = (s8)fetch();
    if (cond) {
        u16 np = (u16)(C.pc + rel);
        idle();
        if (C.e && ((np ^ C.pc) & 0xFF00)) idle();
        C.pc = np;
    }
}

static void step(void) {
    u8 op = fetch();
    u32 a; u16 v; int fam, m;
    switch (op) {
    /* ---- ALU families ---- */
    case 0x01: case 0x03: case 0x05: case 0x07: case 0x0D: case 0x0F: case 0x11: case 0x12: case 0x13: case 0x15: case 0x17: case 0x19: case 0x1D: case 0x1F:
    case 0x21: case 0x23: case 0x25: case 0x27: case 0x2D: case 0x2F: case 0x31: case 0x32: case 0x33: case 0x35: case 0x37: case 0x39: case 0x3D: case 0x3F:
    case 0x41: case 0x43: case 0x45: case 0x47: case 0x4D: case 0x4F: case 0x51: case 0x52: case 0x53: case 0x55: case 0x57: case 0x59: case 0x5D: case 0x5F:
    case 0x61: case 0x63: case 0x65: case 0x67: case 0x6D: case 0x6F: case 0x71: case 0x72: case 0x73: case 0x75: case 0x77: case 0x79: case 0x7D: case 0x7F:
    case 0xA1: case 0xA3: case 0xA5: case 0xA7: case 0xAD: case 0xAF: case 0xB1: case 0xB2: case 0xB3: case 0xB5: case 0xB7: case 0xB9: case 0xBD: case 0xBF:
    case 0xC1: case 0xC3: case 0xC5: case 0xC7: case 0xCD: case 0xCF: case 0xD1: case 0xD2: case 0xD3: case 0xD5: case 0xD7: case 0xD9: case 0xDD: case 0xDF:
    case 0xE1: case 0xE3: case 0xE5: case 0xE7: case 0xED: case 0xEF: case 0xF1: case 0xF2: case 0xF3: case 0xF5: case 0xF7: case 0xF9: case 0xFD: case 0xFF:
    case 0x09: case 0x29: case 0x49: case 0x69: case 0xA9: case 0xC9: case 0xE9:
        fam = op >> 5; m = alu_mode[op & 0x1F];
        if (m == M_IMM) {
            v = M8 ? fetch() : fetch16();
        } else {
            a = ea(m, 0);
            if (M8) v = rd(a); else v = wrapmode(m) ? rd16w(a) : rd16(a);
        }
        alu_op(fam, v, !M8);
        return;
    /* STA */
    case 0x81: case 0x83: case 0x85: case 0x87: case 0x8D: case 0x8F: case 0x91: case 0x92: case 0x93: case 0x95: case 0x97: case 0x99: case 0x9D: case 0x9F:
        m = alu_mode[op & 0x1F]; a = ea(m, 1);
        if (M8) wr(a, (u8)C.a); else if (wrapmode(m)) wr16w(a, C.a); else wr16(a, C.a);
        return;
    /* ---- RMW on memory ---- */
    case 0x06: case 0x26: case 0x46: case 0x66: case 0xC6: case 0xE6:
    case 0x0E: case 0x2E: case 0x4E: case 0x6E: case 0xCE: case 0xEE:
    case 0x16: case 0x36: case 0x56: case 0x76: case 0xD6: case 0xF6:
    case 0x1E: case 0x3E: case 0x5E: case 0x7E: case 0xDE: case 0xFE: {
        static const u8 kind_of[8] = { 0, 1, 2, 3, 0, 0, 4, 5 };
        int kind = kind_of[op >> 5];
        switch (op & 0x1F) { case 0x06: m = M_DP; break; case 0x0E: m = M_ABS; break; case 0x16: m = M_DPX; break; default: m = M_ABX; break; }
        a = ea(m, 1);
        if (M8) { v = rd(a); idle(); v = do_rmw(kind, v, 8); wr(a, (u8)v); }
        else if (wrapmode(m)) { v = rd16w(a); idle(); v = do_rmw(kind, v, 16); wr((a & 0xFF0000) | ((a + 1) & 0xFFFF), (u8)(v >> 8)); wr(a, (u8)v); }
        else { v = rd16(a); idle(); v = do_rmw(kind, v, 16); wr(a + 1, (u8)(v >> 8)); wr(a, (u8)v); }
        return; }
    case 0x0A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(0, C.a & 0xFF, 8); else C.a = do_rmw(0, C.a, 16); return;
    case 0x2A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(1, C.a & 0xFF, 8); else C.a = do_rmw(1, C.a, 16); return;
    case 0x4A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(2, C.a & 0xFF, 8); else C.a = do_rmw(2, C.a, 16); return;
    case 0x6A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(3, C.a & 0xFF, 8); else C.a = do_rmw(3, C.a, 16); return;
    case 0x3A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(4, C.a & 0xFF, 8); else C.a = do_rmw(4, C.a, 16); return;
    case 0x1A: idle(); if (M8) C.a = (C.a & 0xFF00) | do_rmw(5, C.a & 0xFF, 8); else C.a = do_rmw(5, C.a, 16); return;
    /* TSB / TRB */
    case 0x04: case 0x0C: case 0x14: case 0x1C: {
        int trb = op & 0x10;
        m = (op & 8) ? M_ABS : M_DP; a = ea(m, 1);
        if (M8) { v = rd(a); idle(); C.p = (C.p & ~F_Z) | (((C.a & v) & 0xFF) == 0 ? F_Z : 0); v = trb ? (v & ~C.a) : (v | C.a); wr(a, (u8)v); }
        else { v = m == M_DP ? rd16w(a) : rd16(a); idle(); C.p = (C.p & ~F_Z) | (((C.a & v) & 0xFFFF) == 0 ? F_Z : 0); v = trb ? (v & ~C.a) : (v | C.a);
               if (m == M_DP) wr16w(a, v); else { wr(a + 1, (u8)(v >> 8)); wr(a, (u8)v); } }
        return; }
    /* BIT */
    case 0x24: case 0x2C: case 0x34: case 0x3C: case 0x89:
        if (op == 0x89) { v = M8 ? fetch() : fetch16(); C.p = (C.p & ~F_Z) | (((C.a & v) & (M8 ? 0xFF : 0xFFFF)) == 0 ? F_Z : 0); return; }
        m = op == 0x24 ? M_DP : op == 0x2C ? M_ABS : op == 0x34 ? M_DPX : M_ABX; a = ea(m, 0);
        if (M8) { v = rd(a); C.p = (C.p & ~(F_N | F_V | F_Z)) | (v & 0xC0) | (((C.a & v) & 0xFF) == 0 ? F_Z : 0); }
        else { v = wrapmode(m) ? rd16w(a) : rd16(a); C.p = (C.p & ~(F_N | F_V | F_Z)) | ((v >> 8) & 0xC0) | (((C.a & v) & 0xFFFF) == 0 ? F_Z : 0); }
        return;
    /* STX/STY/STZ */
    case 0x84: case 0x8C: case 0x94:
        m = op == 0x84 ? M_DP : op == 0x8C ? M_ABS : M_DPX; a = ea(m, 1);
        if (X8) wr(a, (u8)C.y); else if (wrapmode(m)) wr16w(a, C.y); else wr16(a, C.y);
        return;
    case 0x86: case 0x8E: case 0x96:
        m = op == 0x86 ? M_DP : op == 0x8E ? M_ABS : M_DPY; a = ea(m, 1);
        if (X8) wr(a, (u8)C.x); else if (wrapmode(m)) wr16w(a, C.x); else wr16(a, C.x);
        return;
    case 0x64: case 0x74: case 0x9C: case 0x9E:
        m = op == 0x64 ? M_DP : op == 0x74 ? M_DPX : op == 0x9C ? M_ABS : M_ABX; a = ea(m, 1);
        if (M8) wr(a, 0); else if (wrapmode(m)) wr16w(a, 0); else wr16(a, 0);
        return;
    /* LDX/LDY */
    case 0xA0: case 0xA4: case 0xAC: case 0xB4: case 0xBC:
        if (op == 0xA0) v = X8 ? fetch() : fetch16();
        else { m = op == 0xA4 ? M_DP : op == 0xAC ? M_ABS : op == 0xB4 ? M_DPX : M_ABX; a = ea(m, 0); v = X8 ? rd(a) : (wrapmode(m) ? rd16w(a) : rd16(a)); }
        C.y = v; if (X8) nz8((u8)v); else nz16(v); return;
    case 0xA2: case 0xA6: case 0xAE: case 0xB6: case 0xBE:
        if (op == 0xA2) v = X8 ? fetch() : fetch16();
        else { m = op == 0xA6 ? M_DP : op == 0xAE ? M_ABS : op == 0xB6 ? M_DPY : M_ABY; a = ea(m, 0); v = X8 ? rd(a) : (wrapmode(m) ? rd16w(a) : rd16(a)); }
        C.x = v; if (X8) nz8((u8)v); else nz16(v); return;
    /* CPX/CPY */
    case 0xC0: case 0xC4: case 0xCC:
        if (op == 0xC0) v = X8 ? fetch() : fetch16();
        else { m = op == 0xC4 ? M_DP : M_ABS; a = ea(m, 0); v = X8 ? rd(a) : (wrapmode(m) ? rd16w(a) : rd16(a)); }
        do_cmp(C.y, v, X8 ? 8 : 16); return;
    case 0xE0: case 0xE4: case 0xEC:
        if (op == 0xE0) v = X8 ? fetch() : fetch16();
        else { m = op == 0xE4 ? M_DP : M_ABS; a = ea(m, 0); v = X8 ? rd(a) : (wrapmode(m) ? rd16w(a) : rd16(a)); }
        do_cmp(C.x, v, X8 ? 8 : 16); return;
    /* ---- branches ---- */
    case 0x10: branch(!(C.p & F_N)); return;
    case 0x30: branch(C.p & F_N); return;
    case 0x50: branch(!(C.p & F_V)); return;
    case 0x70: branch(C.p & F_V); return;
    case 0x80: branch(1); return;
    case 0x90: branch(!(C.p & F_C)); return;
    case 0xB0: branch(C.p & F_C); return;
    case 0xD0: branch(!(C.p & F_Z)); return;
    case 0xF0: branch(C.p & F_Z); return;
    case 0x82: v = fetch16(); idle(); C.pc += v; return;
    /* ---- jumps ---- */
    case 0x4C: C.pc = fetch16(); return;
    case 0x5C: v = fetch16(); a = fetch(); C.pc = v; C.pb = (u8)a; return;
    case 0x6C: v = fetch16(); C.pc = rd16w(v); return;
    case 0x7C: v = fetch16(); C.pc = rd16w(((u32)C.pb << 16) | (u16)(v + C.x)); idle(); return;
    case 0xDC: v = fetch16(); C.pc = rd16w(v); C.pb = rd((u16)(v + 2)); return;
    case 0x20: v = fetch16(); idle(); push16(C.pc - 1); C.pc = v; return;
    case 0x22: v = fetch16(); push8(C.pb); idle(); a = fetch(); push16(C.pc - 1); C.pc = v; C.pb = (u8)a; return;
    case 0xFC: { u8 lo = fetch(); push16(C.pc); v = lo | (fetch() << 8); idle(); C.pc = rd16w(((u32)C.pb << 16) | (u16)(v + C.x)); return; }
    case 0x60: idle(); idle(); C.pc = pull16() + 1; return;
    case 0x6B: idle(); idle(); C.pc = pull16() + 1; C.pb = pull8(); return;
    case 0x40:
        idle(); idle(); setp(pull8()); C.pc = pull16();
        if (!C.e) C.pb = pull8();
        return;
    /* ---- flags ---- */
    case 0x18: idle(); C.p &= ~F_C; return;
    case 0x38: idle(); C.p |= F_C; return;
    case 0x58: idle(); C.p &= ~F_I; return;
    case 0x78: idle(); C.p |= F_I; return;
    case 0xB8: idle(); C.p &= ~F_V; return;
    case 0xD8: idle(); C.p &= ~F_D; return;
    case 0xF8: idle(); C.p |= F_D; return;
    case 0xC2: v = fetch(); idle(); setp(C.p & ~v); return;
    case 0xE2: v = fetch(); idle(); setp(C.p | v); return;
    case 0xFB: {
        u8 t = C.e; idle();
        C.e = C.p & F_C; C.p = (C.p & ~F_C) | (t ? F_C : 0);
        if (C.e) { C.p |= 0x30; C.x &= 0xFF; C.y &= 0xFF; C.s = 0x100 | (C.s & 0xFF); }
        return; }
    /* ---- transfers ---- */
    case 0xAA: idle(); if (X8) { C.x = C.a & 0xFF; nz8((u8)C.x); } else { C.x = C.a; nz16(C.x); } return;
    case 0xA8: idle(); if (X8) { C.y = C.a & 0xFF; nz8((u8)C.y); } else { C.y = C.a; nz16(C.y); } return;
    case 0x8A: idle(); if (M8) { C.a = (C.a & 0xFF00) | (C.x & 0xFF); nz8((u8)C.a); } else { C.a = C.x; nz16(C.a); } return;
    case 0x98: idle(); if (M8) { C.a = (C.a & 0xFF00) | (C.y & 0xFF); nz8((u8)C.a); } else { C.a = C.y; nz16(C.a); } return;
    case 0x9B: idle(); C.y = C.x; if (X8) nz8((u8)C.y); else nz16(C.y); return;
    case 0xBB: idle(); C.x = C.y; if (X8) nz8((u8)C.x); else nz16(C.x); return;
    case 0xBA: idle(); C.x = X8 ? (C.s & 0xFF) : C.s; if (X8) nz8((u8)C.x); else nz16(C.x); return;
    case 0x9A: idle(); C.s = C.e ? (0x100 | (C.x & 0xFF)) : C.x; return;
    case 0x5B: idle(); C.d = C.a; nz16(C.d); return;
    case 0x7B: idle(); C.a = C.d; nz16(C.a); return;
    case 0x1B: idle(); C.s = C.e ? (0x100 | (C.a & 0xFF)) : C.a; return;
    case 0x3B: idle(); C.a = C.s; nz16(C.a); return;
    case 0xEB: idle(); idle(); C.a = (C.a >> 8) | (C.a << 8); nz8((u8)C.a); return;
    /* ---- inc/dec registers ---- */
    case 0xE8: idle(); if (X8) { C.x = (u8)(C.x + 1); nz8((u8)C.x); } else { C.x++; nz16(C.x); } return;
    case 0xC8: idle(); if (X8) { C.y = (u8)(C.y + 1); nz8((u8)C.y); } else { C.y++; nz16(C.y); } return;
    case 0xCA: idle(); if (X8) { C.x = (u8)(C.x - 1); nz8((u8)C.x); } else { C.x--; nz16(C.x); } return;
    case 0x88: idle(); if (X8) { C.y = (u8)(C.y - 1); nz8((u8)C.y); } else { C.y--; nz16(C.y); } return;
    /* ---- stack ---- */
    case 0x48: idle(); if (M8) push8((u8)C.a); else push16(C.a); return;
    case 0xDA: idle(); if (X8) push8((u8)C.x); else push16(C.x); return;
    case 0x5A: idle(); if (X8) push8((u8)C.y); else push16(C.y); return;
    case 0x08: idle(); push8(C.p); return;
    case 0x0B: idle(); push16(C.d); return;
    case 0x8B: idle(); push8(C.db); return;
    case 0x4B: idle(); push8(C.pb); return;
    case 0x68: idle(); idle(); if (M8) { C.a = (C.a & 0xFF00) | pull8(); nz8((u8)C.a); } else { C.a = pull16(); nz16(C.a); } return;
    case 0xFA: idle(); idle(); if (X8) { C.x = pull8(); nz8((u8)C.x); } else { C.x = pull16(); nz16(C.x); } return;
    case 0x7A: idle(); idle(); if (X8) { C.y = pull8(); nz8((u8)C.y); } else { C.y = pull16(); nz16(C.y); } return;
    case 0x28: idle(); idle(); setp(pull8()); return;
    case 0x2B: idle(); idle(); C.d = pull16(); nz16(C.d); return;
    case 0xAB: idle(); idle(); C.db = pull8(); nz8(C.db); return;
    case 0xF4: v = fetch16(); push16(v); return;
    case 0xD4: { u8 o = fetch(); if (C.d & 0xFF) idle(); v = rd16w((u16)(C.d + o)); push16(v); return; }
    case 0x62: v = fetch16(); idle(); push16(C.pc + v); return;
    /* ---- block move ---- */
    case 0x44: case 0x54: {
        u8 dst = fetch(), src = fetch(); u8 b;
        C.db = dst;
        b = rd(((u32)src << 16) | C.x); wr(((u32)dst << 16) | C.y, b); idle(); idle();
        if (op == 0x54) { C.x++; C.y++; } else { C.x--; C.y--; }
        if (X8) { C.x &= 0xFF; C.y &= 0xFF; }
        C.a--;
        if (C.a != 0xFFFF) C.pc -= 3;
        return; }
    /* ---- misc ---- */
    case 0xEA: idle(); return;
    case 0x42: fetch(); return;                     /* WDM */
    case 0xCB: idle(); idle(); C.wai = 1; return;
    case 0xDB: idle(); idle(); C.stp = 1; return;
    case 0x00: fetch(); interrupt(0xFFE6, 0xFFFE, 1); return;
    case 0x02: fetch(); interrupt(0xFFE4, 0xFFF4, 0); return;
    }
}

void cpu_run_until(s32 limit) {
    while (g.mclk < limit) {
        if (C.stp) { g.mclk = limit; break; }
        if (g.nmi_pending) {
            g.nmi_pending = 0; C.wai = 0;
            idle(); idle();
            interrupt(0xFFEA, 0xFFFA, 0);
            continue;
        }
        if (g.irq_line) {
            if (C.wai) C.wai = 0;
            if (!(C.p & F_I)) { idle(); idle(); interrupt(0xFFEE, 0xFFFE, 0); continue; }
        }
        if (C.wai) { g.mclk = limit; break; }
        step();
    }
}
