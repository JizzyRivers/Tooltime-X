/* bench.c - runs the capture script for N frames, prints per-section ms/frame and an md5-able checksum of every 10th frame. */
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include "../src/snes/snes.h"
static u64 ticks(void) { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); long n; u8 *rom; int total = atoi(argv[2]), i; LARGE_INTEGER fq; u64 t0, t1, sum = 0; unsigned hash = 2166136261u; u64 ppu_gp = 0, frames_gp = 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); rom = malloc(n); fread(rom, 1, n, f); fclose(f);
    QueryPerformanceFrequency(&fq);
    snes_load(rom, (u32)n); snes_reset(); g.prof_hook = ticks;
    for (i = 0; i < total; i++) {
        u16 pad = 0; u64 p0 = g.prof_ppu;
        if (i < 1800) { if (i >= 400 && ((i - 400) % 120) < 4) pad |= PAD_START; }
        else { int t = i - 1800; pad |= PAD_RIGHT; if ((t % 70) < 22) pad |= PAD_B; if ((t % 130) > 100 && (t % 130) < 108) pad |= PAD_Y; }
        snes_set_pad(0, pad); snes_run_frame();
        if (i >= 1800) { ppu_gp += g.prof_ppu - p0; frames_gp++; }
        if (i % 10 == 0) { int k; for (k = 0; k < 256 * 224; k++) hash = (hash ^ g.ppu.fb[k]) * 16777619u; }
    }
    printf("gameplay frames %llu, ppu %.3f ms/frame, frame hash %08x\n", frames_gp, (double)ppu_gp * 1000.0 / fq.QuadPart / frames_gp, hash);
    return 0;
}
