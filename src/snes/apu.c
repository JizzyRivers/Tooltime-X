/* apu.c - SPC700 + S-DSP. DSP runs at sample granularity (32 kHz), gaussian table is synthesised. */
#include "snes.h"
#include <string.h>

#define A g.apu

static const u8 ipl[64] = {
    0xCD,0xEF,0xBD,0xE8,0x00,0xC6,0x1D,0xD0,0xFC,0x8F,0xAA,0xF4,0x8F,0xBB,0xF5,0x78,
    0xCC,0xF4,0xD0,0xFB,0x2F,0x19,0xEB,0xF4,0xD0,0xFC,0x7E,0xF4,0xD0,0x0B,0xE4,0xF5,
    0xCB,0xF4,0xD7,0x00,0xFC,0xD0,0xF3,0xAB,0x01,0x10,0xEF,0x7E,0xF4,0x10,0xEB,0xBA,
    0xF6,0xDA,0x00,0xBA,0xF4,0xC4,0xF4,0xDD,0x5D,0xD0,0xDB,0x1F,0x00,0x00,0xC0,0xFF };

static const u8 spc_cycles[256] = {
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,6,8,   2,8,4,5,4,5,5,6,5,5,6,5,2,2,4,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,5,4,   2,8,4,5,4,5,5,6,5,5,6,5,2,2,3,8,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,6,6,   2,8,4,5,4,5,5,6,5,5,4,5,2,2,4,3,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,5,5,   2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,2,4,5,   2,8,4,5,4,5,5,6,5,5,5,5,2,2,12,5,
    3,8,4,5,3,4,3,6,2,6,4,4,5,2,4,4,   2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,4,
    3,8,4,5,4,5,4,7,2,5,6,4,5,2,4,9,   2,8,4,5,5,6,6,7,4,5,4,5,2,2,6,3,
    2,8,4,5,3,4,3,6,2,4,5,3,4,3,4,3,   2,8,4,5,4,5,5,6,3,4,5,4,2,2,4,3 };

/* ---------------------------------------------------------------- SPC700 */
#define F_N 0x80
#define F_V 0x40
#define F_P 0x20
#define F_B 0x10
#define F_H 0x08
#define F_I 0x04
#define F_Z 0x02
#define F_C 0x01

static void dsp_write(int addr, u8 v);

static u8 spc_rd(u16 a) {
    if (a >= 0xF0 && a < 0x100) {
        switch (a) {
        case 0xF2: return A.dspaddr;
        case 0xF3: return A.dsp[A.dspaddr & 0x7F];
        case 0xF4: case 0xF5: case 0xF6: case 0xF7: return A.in[a - 0xF4];
        case 0xF8: return A.f8;
        case 0xF9: return A.f9;
        case 0xFD: case 0xFE: case 0xFF: { u8 v = A.tout[a - 0xFD]; A.tout[a - 0xFD] = 0; return v; }
        }
        return 0;
    }
    if (a >= 0xFFC0 && A.rom_enabled) return ipl[a - 0xFFC0];
    return A.ram[a];
}

static void spc_wr(u16 a, u8 v) {
    if (a >= 0xF0 && a < 0x100) {
        switch (a) {
        case 0xF1: {
            int i;
            for (i = 0; i < 3; i++) {
                if ((v & (1 << i)) && !(A.ctrl & (1 << i))) { A.tcnt[i] = 0; A.tout[i] = 0; }
                A.ten[i] = (v >> i) & 1;
            }
            if (v & 0x10) { A.in[0] = A.in[1] = 0; }
            if (v & 0x20) { A.in[2] = A.in[3] = 0; }
            A.ctrl = v; A.rom_enabled = (v & 0x80) != 0;
            break; }
        case 0xF2: A.dspaddr = v; break;
        case 0xF3: if (!(A.dspaddr & 0x80)) dsp_write(A.dspaddr, v); break;
        case 0xF4: case 0xF5: case 0xF6: case 0xF7: A.out[a - 0xF4] = v; break;
        case 0xF8: A.f8 = v; break;
        case 0xF9: A.f9 = v; break;
        case 0xFA: case 0xFB: case 0xFC: A.tdiv[a - 0xFA] = v; break;
        }
        return;
    }
    A.ram[a] = v;
}

static inline u8 fetch(void) { return spc_rd(A.pc++); }
static inline u16 fetch16(void) { u16 lo = fetch(); return lo | (u16)(fetch() << 8); }
static inline u16 dp(u8 o) { return (u16)(o | ((A.psw & F_P) ? 0x100 : 0)); }
static inline u8 dprd(u8 o) { return spc_rd(dp(o)); }
static inline void dpwr(u8 o, u8 v) { spc_wr(dp(o), v); }
static inline void push(u8 v) { A.ram[0x100 | A.sp] = v; A.sp--; }
static inline u8 pop(void) { A.sp++; return A.ram[0x100 | A.sp]; }
static inline void push16(u16 v) { push(v >> 8); push((u8)v); }
static inline u16 pop16(void) { u16 lo = pop(); return lo | (u16)(pop() << 8); }

static inline void nz(u8 v) { A.psw = (A.psw & ~(F_N | F_Z)) | (v & 0x80) | (v == 0 ? F_Z : 0); }
static inline void nz16(u16 v) { A.psw = (A.psw & ~(F_N | F_Z)) | ((v >> 8) & 0x80) | (v == 0 ? F_Z : 0); }

static u8 alu(int fam, u8 a, u8 b) {
    int r;
    switch (fam) {
    case 0: r = a | b; nz((u8)r); return (u8)r;
    case 1: r = a & b; nz((u8)r); return (u8)r;
    case 2: r = a ^ b; nz((u8)r); return (u8)r;
    case 3: r = (int)a - b; A.psw = (A.psw & ~F_C) | (a >= b ? F_C : 0); nz((u8)r); return a;   /* CMP: result discarded */
    case 5: b = (u8)~b; /* fallthrough as ADC with ~b */
    default: {
        int c = A.psw & F_C; r = a + b + c;
        A.psw &= ~(F_C | F_H | F_V);
        if (r > 0xFF) A.psw |= F_C;
        if (((a & 15) + (b & 15) + c) > 15) A.psw |= F_H;
        if (~(a ^ b) & (a ^ r) & 0x80) A.psw |= F_V;
        nz((u8)r); return (u8)r; }
    }
}

static void branch(int cond) {
    s8 r = (s8)fetch();
    if (cond) { A.pc = (u16)(A.pc + r); A.cycles += 2; }
}

static int spc_step(void) {
    u8 op = fetch(); int cyc = spc_cycles[op];
    u8 o, v, t; u16 ad, w;
    switch (op) {
    /* ALU families: 0 OR, 1 AND, 2 EOR, 3 CMP, 4 ADC, 5 SBC (op>>5) */
    case 0x08: case 0x28: case 0x48: case 0x68: case 0x88: case 0xA8: v = fetch(); A.a = alu(op >> 5 == 5 ? 5 : op >> 5, A.a, v); if ((op >> 5) == 3) {} break;
    case 0x04: case 0x24: case 0x44: case 0x64: case 0x84: case 0xA4: v = dprd(fetch()); A.a = alu(op >> 5, A.a, v); break;
    case 0x05: case 0x25: case 0x45: case 0x65: case 0x85: case 0xA5: v = spc_rd(fetch16()); A.a = alu(op >> 5, A.a, v); break;
    case 0x06: case 0x26: case 0x46: case 0x66: case 0x86: case 0xA6: v = spc_rd(dp(A.x)); A.a = alu(op >> 5, A.a, v); break;
    case 0x07: case 0x27: case 0x47: case 0x67: case 0x87: case 0xA7: o = fetch(); ad = (u16)(dprd((u8)(o + A.x)) | (dprd((u8)(o + A.x + 1)) << 8)); v = spc_rd(ad); A.a = alu(op >> 5, A.a, v); break;
    case 0x14: case 0x34: case 0x54: case 0x74: case 0x94: case 0xB4: v = dprd((u8)(fetch() + A.x)); A.a = alu(op >> 5, A.a, v); break;
    case 0x15: case 0x35: case 0x55: case 0x75: case 0x95: case 0xB5: v = spc_rd((u16)(fetch16() + A.x)); A.a = alu(op >> 5, A.a, v); break;
    case 0x16: case 0x36: case 0x56: case 0x76: case 0x96: case 0xB6: v = spc_rd((u16)(fetch16() + A.y)); A.a = alu(op >> 5, A.a, v); break;
    case 0x17: case 0x37: case 0x57: case 0x77: case 0x97: case 0xB7: o = fetch(); ad = (u16)((dprd(o) | (dprd((u8)(o + 1)) << 8)) + A.y); v = spc_rd(ad); A.a = alu(op >> 5, A.a, v); break;
    /* dd,ds ; (X),(Y) ; d,#i */
    case 0x09: case 0x29: case 0x49: case 0x69: case 0x89: case 0xA9: {
        u8 s = fetch(), d = fetch(); u8 sv = dprd(s), dv = dprd(d); u8 r = alu(op >> 5, dv, sv); if ((op >> 5) != 3) dpwr(d, r); break; }
    case 0x19: case 0x39: case 0x59: case 0x79: case 0x99: case 0xB9: {
        u8 sv = spc_rd(dp(A.y)), dv = spc_rd(dp(A.x)); u8 r = alu(op >> 5, dv, sv); if ((op >> 5) != 3) spc_wr(dp(A.x), r); break; }
    case 0x18: case 0x38: case 0x58: case 0x78: case 0x98: case 0xB8: {
        u8 i = fetch(), d = fetch(); u8 dv = dprd(d); u8 r = alu(op >> 5, dv, i); if ((op >> 5) != 3) dpwr(d, r); break; }
    /* RMW */
    case 0x0B: case 0x2B: case 0x4B: case 0x6B: case 0x8B: case 0xAB:
    case 0x1B: case 0x3B: case 0x5B: case 0x7B: case 0x9B: case 0xBB:
    case 0x0C: case 0x2C: case 0x4C: case 0x6C: case 0x8C: case 0xAC: {
        int kind = op >> 5; u16 a2;
        if ((op & 0x0F) == 0x0B) { o = fetch(); if (op & 0x10) o = (u8)(o + A.x); a2 = dp(o); } else a2 = fetch16();
        v = spc_rd(a2);
        switch (kind) {
        case 0: A.psw = (A.psw & ~F_C) | (v >> 7); v <<= 1; break;
        case 1: t = A.psw & F_C; A.psw = (A.psw & ~F_C) | (v >> 7); v = (u8)((v << 1) | t); break;
        case 2: A.psw = (A.psw & ~F_C) | (v & 1); v >>= 1; break;
        case 3: t = A.psw & F_C; A.psw = (A.psw & ~F_C) | (v & 1); v = (u8)((v >> 1) | (t << 7)); break;
        case 4: v--; break;
        default: v++; break;
        }
        nz(v); spc_wr(a2, v); break; }
    case 0x1C: A.psw = (A.psw & ~F_C) | (A.a >> 7); A.a <<= 1; nz(A.a); break;
    case 0x3C: t = A.psw & F_C; A.psw = (A.psw & ~F_C) | (A.a >> 7); A.a = (u8)((A.a << 1) | t); nz(A.a); break;
    case 0x5C: A.psw = (A.psw & ~F_C) | (A.a & 1); A.a >>= 1; nz(A.a); break;
    case 0x7C: t = A.psw & F_C; A.psw = (A.psw & ~F_C) | (A.a & 1); A.a = (u8)((A.a >> 1) | (t << 7)); nz(A.a); break;
    case 0x9C: A.a--; nz(A.a); break;
    case 0xBC: A.a++; nz(A.a); break;
    case 0x1D: A.x--; nz(A.x); break;
    case 0x3D: A.x++; nz(A.x); break;
    case 0xDC: A.y--; nz(A.y); break;
    case 0xFC: A.y++; nz(A.y); break;
    /* loads */
    case 0xE8: A.a = fetch(); nz(A.a); break;
    case 0xE4: A.a = dprd(fetch()); nz(A.a); break;
    case 0xF4: A.a = dprd((u8)(fetch() + A.x)); nz(A.a); break;
    case 0xE5: A.a = spc_rd(fetch16()); nz(A.a); break;
    case 0xF5: A.a = spc_rd((u16)(fetch16() + A.x)); nz(A.a); break;
    case 0xF6: A.a = spc_rd((u16)(fetch16() + A.y)); nz(A.a); break;
    case 0xE6: A.a = spc_rd(dp(A.x)); nz(A.a); break;
    case 0xBF: A.a = spc_rd(dp(A.x)); A.x++; nz(A.a); break;
    case 0xE7: o = fetch(); ad = (u16)(dprd((u8)(o + A.x)) | (dprd((u8)(o + A.x + 1)) << 8)); A.a = spc_rd(ad); nz(A.a); break;
    case 0xF7: o = fetch(); ad = (u16)((dprd(o) | (dprd((u8)(o + 1)) << 8)) + A.y); A.a = spc_rd(ad); nz(A.a); break;
    case 0xCD: A.x = fetch(); nz(A.x); break;
    case 0xF8: A.x = dprd(fetch()); nz(A.x); break;
    case 0xF9: A.x = dprd((u8)(fetch() + A.y)); nz(A.x); break;
    case 0xE9: A.x = spc_rd(fetch16()); nz(A.x); break;
    case 0x8D: A.y = fetch(); nz(A.y); break;
    case 0xEB: A.y = dprd(fetch()); nz(A.y); break;
    case 0xFB: A.y = dprd((u8)(fetch() + A.x)); nz(A.y); break;
    case 0xEC: A.y = spc_rd(fetch16()); nz(A.y); break;
    /* stores */
    case 0xC4: dpwr(fetch(), A.a); break;
    case 0xD4: dpwr((u8)(fetch() + A.x), A.a); break;
    case 0xC5: spc_wr(fetch16(), A.a); break;
    case 0xD5: spc_wr((u16)(fetch16() + A.x), A.a); break;
    case 0xD6: spc_wr((u16)(fetch16() + A.y), A.a); break;
    case 0xC6: spc_wr(dp(A.x), A.a); break;
    case 0xAF: spc_wr(dp(A.x), A.a); A.x++; break;
    case 0xC7: o = fetch(); ad = (u16)(dprd((u8)(o + A.x)) | (dprd((u8)(o + A.x + 1)) << 8)); spc_wr(ad, A.a); break;
    case 0xD7: o = fetch(); ad = (u16)((dprd(o) | (dprd((u8)(o + 1)) << 8)) + A.y); spc_wr(ad, A.a); break;
    case 0xD8: dpwr(fetch(), A.x); break;
    case 0xD9: dpwr((u8)(fetch() + A.y), A.x); break;
    case 0xC9: spc_wr(fetch16(), A.x); break;
    case 0xCB: dpwr(fetch(), A.y); break;
    case 0xDB: dpwr((u8)(fetch() + A.x), A.y); break;
    case 0xCC: spc_wr(fetch16(), A.y); break;
    case 0x8F: v = fetch(); o = fetch(); dpwr(o, v); break;
    case 0xFA: o = fetch(); v = dprd(o); dpwr(fetch(), v); break;
    /* register moves */
    case 0x5D: A.x = A.a; nz(A.x); break;
    case 0xFD: A.y = A.a; nz(A.y); break;
    case 0x7D: A.a = A.x; nz(A.a); break;
    case 0xDD: A.a = A.y; nz(A.a); break;
    case 0x9D: A.x = A.sp; nz(A.x); break;
    case 0xBD: A.sp = A.x; break;
    /* compares X/Y */
    case 0xC8: v = fetch(); A.psw = (A.psw & ~F_C) | (A.x >= v ? F_C : 0); nz((u8)(A.x - v)); break;
    case 0x3E: v = dprd(fetch()); A.psw = (A.psw & ~F_C) | (A.x >= v ? F_C : 0); nz((u8)(A.x - v)); break;
    case 0x1E: v = spc_rd(fetch16()); A.psw = (A.psw & ~F_C) | (A.x >= v ? F_C : 0); nz((u8)(A.x - v)); break;
    case 0xAD: v = fetch(); A.psw = (A.psw & ~F_C) | (A.y >= v ? F_C : 0); nz((u8)(A.y - v)); break;
    case 0x7E: v = dprd(fetch()); A.psw = (A.psw & ~F_C) | (A.y >= v ? F_C : 0); nz((u8)(A.y - v)); break;
    case 0x5E: v = spc_rd(fetch16()); A.psw = (A.psw & ~F_C) | (A.y >= v ? F_C : 0); nz((u8)(A.y - v)); break;
    /* 16-bit */
    case 0xBA: o = fetch(); A.a = dprd(o); A.y = dprd((u8)(o + 1)); nz16((u16)(A.a | (A.y << 8))); break;
    case 0xDA: o = fetch(); dpwr(o, A.a); dpwr((u8)(o + 1), A.y); break;
    case 0x3A: o = fetch(); w = (u16)(dprd(o) | (dprd((u8)(o + 1)) << 8)); w++; dpwr(o, (u8)w); dpwr((u8)(o + 1), (u8)(w >> 8)); nz16(w); break;
    case 0x1A: o = fetch(); w = (u16)(dprd(o) | (dprd((u8)(o + 1)) << 8)); w--; dpwr(o, (u8)w); dpwr((u8)(o + 1), (u8)(w >> 8)); nz16(w); break;
    case 0x7A: o = fetch(); { u16 d = (u16)(dprd(o) | (dprd((u8)(o + 1)) << 8)); u16 ya = (u16)(A.a | (A.y << 8)); int lo, hi, c;
        lo = ya & 0xFF; lo += d & 0xFF; c = lo > 0xFF;
        hi = (ya >> 8) + (d >> 8) + c;
        A.psw &= ~(F_C | F_H | F_V);
        if (hi > 0xFF) A.psw |= F_C;
        if ((((ya >> 8) & 15) + ((d >> 8) & 15) + c) > 15) A.psw |= F_H;
        if (~((ya >> 8) ^ (d >> 8)) & ((ya >> 8) ^ hi) & 0x80) A.psw |= F_V;
        A.a = (u8)lo; A.y = (u8)hi; nz16((u16)(A.a | (A.y << 8))); } break;
    case 0x9A: o = fetch(); { u16 d = (u16)(dprd(o) | (dprd((u8)(o + 1)) << 8)); u16 ya = (u16)(A.a | (A.y << 8)); int lo, hi, c;
        u16 nd = (u16)~d;
        lo = (ya & 0xFF) + (nd & 0xFF) + 1; c = lo > 0xFF;
        hi = (ya >> 8) + (nd >> 8) + c;
        A.psw &= ~(F_C | F_H | F_V);
        if (hi > 0xFF) A.psw |= F_C;
        if ((((ya >> 8) & 15) + ((nd >> 8) & 15) + c) > 15) A.psw |= F_H;
        if (~((ya >> 8) ^ (nd >> 8)) & ((ya >> 8) ^ hi) & 0x80) A.psw |= F_V;
        A.a = (u8)lo; A.y = (u8)hi; nz16((u16)(A.a | (A.y << 8))); } break;
    case 0x5A: o = fetch(); { u16 d = (u16)(dprd(o) | (dprd((u8)(o + 1)) << 8)); u16 ya = (u16)(A.a | (A.y << 8));
        A.psw = (A.psw & ~F_C) | (ya >= d ? F_C : 0); nz16((u16)(ya - d)); } break;
    case 0xCF: w = (u16)(A.y * A.a); A.a = (u8)w; A.y = (u8)(w >> 8); nz(A.y); break;
    case 0x9E: {
        u32 ya = (u32)(A.a | (A.y << 8));
        A.psw &= ~(F_V | F_H);
        if (A.y >= A.x) A.psw |= F_V;
        if ((A.y & 15) >= (A.x & 15)) A.psw |= F_H;
        if (A.y < (A.x << 1)) { A.a = (u8)(ya / A.x); A.y = (u8)(ya % A.x); }
        else { u32 d = 256 - A.x; A.a = (u8)(255 - (ya - ((u32)A.x << 9)) / d); A.y = (u8)(A.x + (ya - ((u32)A.x << 9)) % d); }
        nz(A.a); break; }
    case 0xDF: if ((A.psw & F_C) || A.a > 0x99) { A.a += 0x60; A.psw |= F_C; } if ((A.psw & F_H) || (A.a & 15) > 9) A.a += 6; nz(A.a); break;
    case 0xBE: if (!(A.psw & F_C) || A.a > 0x99) { A.a -= 0x60; A.psw &= ~F_C; } if (!(A.psw & F_H) || (A.a & 15) > 9) A.a -= 6; nz(A.a); break;
    case 0x9F: A.a = (u8)((A.a >> 4) | (A.a << 4)); nz(A.a); break;
    /* bit ops with memory */
    case 0x0A: case 0x2A: case 0x4A: case 0x6A: case 0x8A: case 0xAA: case 0xCA: case 0xEA: {
        u16 m = fetch16(); u16 a2 = m & 0x1FFF; int bit = m >> 13; int b = (spc_rd(a2) >> bit) & 1; int c = A.psw & F_C;
        switch (op) {
        case 0x0A: c |= b; break;
        case 0x2A: c |= !b; break;
        case 0x4A: c &= b; break;
        case 0x6A: c &= !b; break;
        case 0x8A: c ^= b; break;
        case 0xAA: c = b; break;
        case 0xCA: v = spc_rd(a2); v = (u8)((v & ~(1 << bit)) | ((c ? 1 : 0) << bit)); spc_wr(a2, v); break;
        case 0xEA: v = spc_rd(a2); v ^= (u8)(1 << bit); spc_wr(a2, v); break;
        }
        if (op != 0xCA && op != 0xEA) A.psw = (A.psw & ~F_C) | (c ? F_C : 0);
        break; }
    case 0x02: case 0x22: case 0x42: case 0x62: case 0x82: case 0xA2: case 0xC2: case 0xE2:
        o = fetch(); dpwr(o, dprd(o) | (u8)(1 << (op >> 5))); break;
    case 0x12: case 0x32: case 0x52: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2:
        o = fetch(); dpwr(o, dprd(o) & (u8)~(1 << (op >> 5))); break;
    case 0x03: case 0x23: case 0x43: case 0x63: case 0x83: case 0xA3: case 0xC3: case 0xE3:
        o = fetch(); branch((dprd(o) >> (op >> 5)) & 1); break;
    case 0x13: case 0x33: case 0x53: case 0x73: case 0x93: case 0xB3: case 0xD3: case 0xF3:
        o = fetch(); branch(!((dprd(o) >> (op >> 5)) & 1)); break;
    case 0x0E: ad = fetch16(); v = spc_rd(ad); nz((u8)(A.a - v)); spc_wr(ad, v | A.a); break;
    case 0x4E: ad = fetch16(); v = spc_rd(ad); nz((u8)(A.a - v)); spc_wr(ad, v & ~A.a); break;
    /* flags */
    case 0x20: A.psw &= ~F_P; break;
    case 0x40: A.psw |= F_P; break;
    case 0x60: A.psw &= ~F_C; break;
    case 0x80: A.psw |= F_C; break;
    case 0xA0: A.psw |= F_I; break;
    case 0xC0: A.psw &= ~F_I; break;
    case 0xE0: A.psw &= ~(F_V | F_H); break;
    case 0xED: A.psw ^= F_C; break;
    /* stack */
    case 0x0D: push(A.psw); break;
    case 0x2D: push(A.a); break;
    case 0x4D: push(A.x); break;
    case 0x6D: push(A.y); break;
    case 0x8E: A.psw = pop(); break;
    case 0xAE: A.a = pop(); break;
    case 0xCE: A.x = pop(); break;
    case 0xEE: A.y = pop(); break;
    /* branches / control */
    case 0x10: branch(!(A.psw & F_N)); break;
    case 0x30: branch(A.psw & F_N); break;
    case 0x50: branch(!(A.psw & F_V)); break;
    case 0x70: branch(A.psw & F_V); break;
    case 0x90: branch(!(A.psw & F_C)); break;
    case 0xB0: branch(A.psw & F_C); break;
    case 0xD0: branch(!(A.psw & F_Z)); break;
    case 0xF0: branch(A.psw & F_Z); break;
    case 0x2F: branch(1); break;
    case 0x2E: o = fetch(); branch(dprd(o) != A.a); break;
    case 0xDE: o = fetch(); branch(dprd((u8)(o + A.x)) != A.a); break;
    case 0x6E: o = fetch(); v = (u8)(dprd(o) - 1); dpwr(o, v); branch(v != 0); break;
    case 0xFE: A.y--; branch(A.y != 0); break;
    case 0x5F: A.pc = fetch16(); break;
    case 0x1F: ad = (u16)(fetch16() + A.x); A.pc = (u16)(spc_rd(ad) | (spc_rd((u16)(ad + 1)) << 8)); break;
    case 0x3F: ad = fetch16(); push16(A.pc); A.pc = ad; break;
    case 0x4F: o = fetch(); push16(A.pc); A.pc = (u16)(0xFF00 | o); break;
    case 0x6F: A.pc = pop16(); break;
    case 0x7F: A.psw = pop(); A.pc = pop16(); break;
    case 0x01: case 0x11: case 0x21: case 0x31: case 0x41: case 0x51: case 0x61: case 0x71:
    case 0x81: case 0x91: case 0xA1: case 0xB1: case 0xC1: case 0xD1: case 0xE1: case 0xF1:
        ad = (u16)(0xFFDE - 2 * (op >> 4)); push16(A.pc); A.pc = (u16)(spc_rd(ad) | (spc_rd((u16)(ad + 1)) << 8)); break;
    case 0x0F: push16(A.pc); push(A.psw); A.psw = (A.psw | F_B) & ~F_I; A.pc = (u16)(spc_rd(0xFFDE) | (spc_rd(0xFFDF) << 8)); break;
    case 0xEF: case 0xFF: A.pc--; break;
    case 0x00: break;
    }
    return cyc;
}

/* ---------------------------------------------------------------- DSP */
static s16 gw[256][4];
static int gw_ready;
static const u16 rate_tab[32] = { 0,2048,1536,1280,1024,768,640,512,384,320,256,192,160,128,96,80,64,48,40,32,24,20,16,12,10,8,6,5,4,3,2,1 };
static int kon_pending;

static double my_exp(double x) { /* exp(-y) for y>=0, by squaring (1 - y/1024)^1024 style */
    double r = 1.0 - x / 4096.0; int i;
    for (i = 0; i < 12; i++) r *= r;
    return r;
}

static void gauss_init(void) {
    int f, k;
    for (f = 0; f < 256; f++) {
        double w[4], sum = 0, fr = f / 256.0; int tot = 0, big = 1;
        for (k = 0; k < 4; k++) {
            double d = (k - 1) - fr; if (d < 0) d = -d;
            w[k] = my_exp(d * d / (2.0 * 0.397)); sum += w[k];
        }
        for (k = 0; k < 4; k++) { gw[f][k] = (s16)(w[k] * 2048.0 / sum + 0.5); tot += gw[f][k]; if (gw[f][k] > gw[f][big]) big = k; }
        gw[f][big] += (s16)(2048 - tot);
    }
    gw_ready = 1;
}

static void dsp_write(int addr, u8 v) {
    A.dsp[addr] = v;
    if (addr == 0x4C) kon_pending |= v;
    if (addr == 0x7C) A.dsp[0x7C] = 0;
}

static void brr_decode(int vi) {
    int a = A.v[vi].brr_addr, i;
    u8 h = A.ram[a & 0xFFFF]; int range = h >> 4, filter = (h >> 2) & 3;
    int p1 = A.v[vi].hist1, p2 = A.v[vi].hist2;
    s16 *out = &A.v[vi].smp[3];
    A.v[vi].lastend = h;
    for (i = 0; i < 16; i++) {
        int byte = A.ram[(a + 1 + (i >> 1)) & 0xFFFF];
        int s = (i & 1) ? (byte & 15) : (byte >> 4);
        if (s >= 8) s -= 16;
        if (range <= 12) s = (s << range) >> 1; else s = s < 0 ? -2048 : 0;
        switch (filter) {
        case 1: s += p1 + ((-p1) >> 4); break;
        case 2: s += (p1 << 1) + ((-((p1 << 1) + p1)) >> 5) - p2 + (p2 >> 4); break;
        case 3: s += (p1 << 1) + ((-(p1 + (p1 << 2) + (p1 << 3))) >> 6) - p2 + (((p2 << 1) + p2) >> 4); break;
        }
        if (s > 32767) s = 32767; else if (s < -32768) s = -32768;
        s = (s16)(s << 1) >> 1;                /* wrap to 15 bits like the hardware */
        p2 = p1; p1 = s;
        out[i] = (s16)(s << 1);
    }
    A.v[vi].hist1 = p1; A.v[vi].hist2 = p2;
    A.v[vi].brr_addr = (u16)(a + 9);
}

static int rate_hit(int r) { return r && (A.counter % rate_tab[r]) == 0; }

static int clamp16(int v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : v); }

static void dsp_sample(void) {
    int vi, mixl = 0, mixr = 0, echol = 0, echor = 0;
    u8 *r = A.dsp;
    int flg = r[0x6C];
    int koff = r[0x5C], pmon = r[0x2D], non = r[0x3D], eon = r[0x4D];
    int outl, outr;
    if (!gw_ready) gauss_init();
    A.counter = (A.counter + 1) % 30720;
    /* noise */
    if (rate_hit(flg & 0x1F)) { int n = A.noise; A.noise = (n >> 1) | (((n << 14) ^ (n << 13)) & 0x4000); }
    if (flg & 0x80) { int i; for (i = 0; i < 8; i++) { A.v[i].on = 0; A.v[i].env = 0; } kon_pending = 0; }
    for (vi = 0; vi < 8; vi++) {
        u8 *vr = &r[vi * 16];
        int pitch, s, env, i, f;
        if (kon_pending & (1 << vi)) {
            u32 dir = (u32)r[0x5D] << 8, e = (dir + vr[4] * 4) & 0xFFFF;
            A.v[vi].brr_addr = (u16)(A.ram[e] | (A.ram[(e + 1) & 0xFFFF] << 8));
            A.v[vi].hist1 = A.v[vi].hist2 = 0;
            memset(A.v[vi].smp, 0, sizeof A.v[vi].smp);
            brr_decode(vi);
            A.v[vi].brr_pos = 0; A.v[vi].env = 0; A.v[vi].state = 0; A.v[vi].on = 1; A.v[vi].out = 0;
            r[0x7C] &= ~(1 << vi);
        }
        if (koff & (1 << vi)) { if (A.v[vi].on) A.v[vi].state = 3; }
        if (!A.v[vi].on) { A.v[vi].out = 0; vr[8] = 0; vr[9] = 0; continue; }
        /* pitch + modulation */
        pitch = vr[2] | ((vr[3] & 0x3F) << 8);
        if ((pmon & (1 << vi)) && vi > 0) pitch += ((A.v[vi - 1].out >> 5) * pitch) >> 10;
        if (pitch < 0) pitch = 0; if (pitch > 0x3FFF) pitch = 0x3FFF;
        /* interpolate */
        i = A.v[vi].brr_pos >> 12; f = (A.v[vi].brr_pos >> 4) & 0xFF;
        s = (gw[f][0] * A.v[vi].smp[i] + gw[f][1] * A.v[vi].smp[i + 1] + gw[f][2] * A.v[vi].smp[i + 2] + gw[f][3] * A.v[vi].smp[i + 3]) >> 11;
        s = clamp16(s);
        if (non & (1 << vi)) s = (s16)(A.noise << 1);
        /* envelope */
        env = A.v[vi].env;
        if (A.v[vi].state == 3) {
            env -= 8; if (env <= 0) { env = 0; A.v[vi].on = 0; }
        } else if (vr[5] & 0x80) {
            int rate;
            switch (A.v[vi].state) {
            case 0: rate = (vr[5] & 15) * 2 + 1; if (rate_hit(rate)) { env += rate == 31 ? 1024 : 32; if (env >= 0x7E0) A.v[vi].state = 1; if (env > 0x7FF) env = 0x7FF; } break;
            case 1: rate = ((vr[5] >> 4) & 7) * 2 + 16; if (rate_hit(rate)) { env -= ((env - 1) >> 8) + 1; if ((env >> 8) == (vr[6] >> 5)) A.v[vi].state = 2; if (env < 0) env = 0; } break;
            default: rate = vr[6] & 31; if (rate_hit(rate)) { env -= ((env - 1) >> 8) + 1; if (env < 0) env = 0; } break;
            }
        } else {
            int gain = vr[7];
            if (!(gain & 0x80)) env = (gain & 0x7F) << 4;
            else if (rate_hit(gain & 31)) switch ((gain >> 5) & 3) {
                case 0: env -= 32; if (env < 0) env = 0; break;
                case 1: env -= ((env - 1) >> 8) + 1; if (env < 0) env = 0; break;
                case 2: env += 32; if (env > 0x7FF) env = 0x7FF; break;
                default: env += env < 0x600 ? 32 : 8; if (env > 0x7FF) env = 0x7FF; break;
            }
        }
        A.v[vi].env = env;
        s = (s * env) >> 11;
        A.v[vi].out = s;
        vr[8] = (u8)(env >> 4); vr[9] = (u8)(s >> 8);
        mixl += (s * (s8)vr[0]) >> 7;
        mixr += (s * (s8)vr[1]) >> 7;
        if (eon & (1 << vi)) { echol += (s * (s8)vr[0]) >> 7; echor += (s * (s8)vr[1]) >> 7; }
        /* advance sample position */
        A.v[vi].brr_pos += pitch;
        while (A.v[vi].brr_pos >= (16 << 12)) {
            int hdr = A.v[vi].lastend;
            A.v[vi].brr_pos -= 16 << 12;
            A.v[vi].smp[0] = A.v[vi].smp[16]; A.v[vi].smp[1] = A.v[vi].smp[17]; A.v[vi].smp[2] = A.v[vi].smp[18];
            if (hdr & 1) {
                r[0x7C] |= 1 << vi;
                if (hdr & 2) { u32 dir = (u32)r[0x5D] << 8, e = (dir + vr[4] * 4 + 2) & 0xFFFF; A.v[vi].brr_addr = (u16)(A.ram[e] | (A.ram[(e + 1) & 0xFFFF] << 8)); }
                else { A.v[vi].on = 0; A.v[vi].env = 0; break; }
            }
            brr_decode(vi);
        }
    }
    kon_pending = 0;
    /* master + echo */
    mixl = clamp16(mixl); mixr = clamp16(mixr);
    {
        u32 ebase = (u32)r[0x6D] << 8; u32 elen = r[0x7D] ? (u32)r[0x7D] * 2048 : 4;
        u32 ea = (ebase + (u32)A.echo_pos) & 0xFFFF;
        int el = (s16)(A.ram[ea] | (A.ram[(ea + 1) & 0xFFFF] << 8)), er = (s16)(A.ram[(ea + 2) & 0xFFFF] | (A.ram[(ea + 3) & 0xFFFF] << 8));
        int i, fl = 0, fr = 0;
        A.fir_l[A.fir_pos] = (s16)(el >> 1); A.fir_r[A.fir_pos] = (s16)(er >> 1);
        A.fir_pos = (A.fir_pos + 1) & 7;
        for (i = 0; i < 8; i++) {
            int idx = (A.fir_pos + i) & 7;                  /* i = 0 oldest ... 7 newest */
            fl += A.fir_l[idx] * (s8)r[0x0F + i * 16];
            fr += A.fir_r[idx] * (s8)r[0x0F + i * 16];
        }
        fl = clamp16(fl >> 6); fr = clamp16(fr >> 6);
        if (!(flg & 0x20)) {
            int wl = clamp16(echol + ((fl * (s8)r[0x0D]) >> 7)), wr = clamp16(echor + ((fr * (s8)r[0x0D]) >> 7));
            A.ram[ea] = (u8)(wl & 0xFE); A.ram[(ea + 1) & 0xFFFF] = (u8)(wl >> 8);
            A.ram[(ea + 2) & 0xFFFF] = (u8)(wr & 0xFE); A.ram[(ea + 3) & 0xFFFF] = (u8)(wr >> 8);
        }
        A.echo_pos += 4; if ((u32)A.echo_pos >= elen) A.echo_pos = 0;
        outl = clamp16(((mixl * (s8)r[0x0C]) >> 7) + ((fl * (s8)r[0x2C]) >> 7));
        outr = clamp16(((mixr * (s8)r[0x1C]) >> 7) + ((fr * (s8)r[0x3C]) >> 7));
    }
    if (flg & 0x40) outl = outr = 0;
    if (g.audio_count < 2048) { g.audio[g.audio_count * 2] = (s16)outl; g.audio[g.audio_count * 2 + 1] = (s16)outr; g.audio_count++; }
}

/* ---------------------------------------------------------------- glue */
void apu_init(void) { memset(&g.apu, 0, sizeof g.apu); kon_pending = 0; }
void apu_reset(void) {
    memset(&g.apu, 0, sizeof g.apu);
    A.pc = (u16)(ipl[0x3E] | (ipl[0x3F] << 8));
    A.sp = 0xEF; A.rom_enabled = 1; A.ctrl = 0xB0; A.noise = 0x4000;
    A.dsp[0x6C] = 0xE0;
    A.clock = 0;
}

u8 apu_port_read(int p) { apu_run_to(g.total_mclk + g.mclk); return A.out[p]; }
void apu_port_write(int p, u8 v) { apu_run_to(g.total_mclk + g.mclk); A.in[p] = v; }

void apu_run_to(u64 mclk_total) {
    u64 prof0 = g.prof_hook ? g.prof_hook() : 0;
    u64 target = (mclk_total * 3125u) >> 16;      /* ~ master * 1.024MHz / 21.477MHz */
    while (A.clock < target) {
        int c = spc_step() + A.cycles; A.cycles = 0;
        int i;
        A.clock += c;
        for (i = 0; i < 3; i++) {
            int period = i == 2 ? 16 : 128;
            A.tsub[i] += c;
            while (A.tsub[i] >= period) {
                A.tsub[i] -= period;
                if (A.ten[i]) { A.tcnt[i]++; if (A.tcnt[i] == (A.tdiv[i] ? A.tdiv[i] : 256) || (A.tdiv[i] == 0 && A.tcnt[i] == 0)) { A.tcnt[i] = 0; A.tout[i] = (A.tout[i] + 1) & 15; } }
            }
        }
        A.dsp_div += c;
        while (A.dsp_div >= 32) { A.dsp_div -= 32; dsp_sample(); }
    }
    if (g.prof_hook) g.prof_apu += g.prof_hook() - prof0;
}
