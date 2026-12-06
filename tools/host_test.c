/* host_test.c - headless harness: runs the core on the PC, dumps frames as PPM, optional pad script. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/snes/snes.h"

static void dump(const char *name) {
    FILE *f = fopen(name, "wb"); int y, x; int h = g.ppu.fb_lines ? g.ppu.fb_lines : 224;
    fprintf(f, "P6\n256 %d\n255\n", h);
    for (y = 0; y < h; y++) for (x = 0; x < 256; x++) { u32 c = g.ppu.fb[y * 256 + x]; fputc(c >> 16, f); fputc(c >> 8, f); fputc(c, f); }
    fclose(f);
}

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); long n; u8 *rom; int frames = atoi(argv[2]); int i; const char *prefix = argv[3];
    long totalaud = 0; FILE *wav = 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); rom = malloc(n); fread(rom, 1, n, f); fclose(f);
    snes_load(rom, (u32)n); snes_reset();
    if (argc > 4) wav = fopen(argv[4], "wb");
    for (i = 0; i < frames; i++) {
        u16 pad = 0;
        /* argv[5..]: "frame:buttonmask(hex):len" */
        int k;
        for (k = 5; k < argc; k++) { int fr, len; unsigned m; sscanf(argv[k], "%d:%x:%d", &fr, &m, &len); if (i >= fr && i < fr + len) pad |= (u16)m; }
        snes_set_pad(0, pad);
        snes_run_frame();
        if (wav) fwrite(g.audio, 4, g.audio_count, wav);
        totalaud += g.audio_count;
        if (i % 60 == 59 || i == frames - 1) {
            char nm[256]; sprintf(nm, "%s_%04d.ppm", prefix, i + 1); dump(nm);
            printf("frame %d pc=%02X:%04X a=%04X x=%04X y=%04X s=%04X p=%02X e=%d inidisp=%02X tm=%02X mode=%d nmi=%02X audio=%ld spc=%04X\n",
                i + 1, g.cpu.pb, g.cpu.pc, g.cpu.a, g.cpu.x, g.cpu.y, g.cpu.s, g.cpu.p, g.cpu.e, g.ppu.inidisp, g.ppu.tm, g.ppu.bgmode & 7, g.nmitimen, totalaud, g.apu.pc);
        }
    }
    if (wav) fclose(wav);
    return 0;
}
