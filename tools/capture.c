/* capture.c - plays the game with a simple script and records raw video + audio for the dashboard clip.
 * usage: capture rom out_prefix start_frame num_frames   -> prefix.rgb (256x224 rgb24 per frame), prefix.pcm (s16le stereo 32k) */
#include <stdio.h>
#include <stdlib.h>
#include "../src/snes/snes.h"
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); long n; u8 *rom; char nm[300]; int start = atoi(argv[3]), num = atoi(argv[4]), i;
    FILE *v, *a;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET); rom = malloc(n); fread(rom, 1, n, f); fclose(f);
    snes_load(rom, (u32)n); snes_reset();
    sprintf(nm, "%s.rgb", argv[2]); v = fopen(nm, "wb"); sprintf(nm, "%s.pcm", argv[2]); a = fopen(nm, "wb");
    for (i = 0; i < start + num; i++) {
        u16 pad = 0;
        if (i < start) { if (i >= 400 && ((i - 400) % 120) < 4) pad |= PAD_START; }          /* menu navigation, as in the earlier run */
        else {
            int t = i - start;
            pad |= PAD_RIGHT;
            if ((t % 70) < 22) pad |= PAD_B;                                                  /* jump */
            if ((t % 130) > 100 && (t % 130) < 108) pad |= PAD_Y;                             /* attack */
        }
        snes_set_pad(0, pad);
        snes_run_frame();
        if (i >= start) {
            int y, x;
            for (y = 0; y < 224; y++) for (x = 0; x < 256; x++) { u32 c = g.ppu.fb[y * 256 + x]; fputc(c >> 16, v); fputc(c >> 8, v); fputc(c, v); }
            fwrite(g.audio, 4, g.audio_count, a);
        }
    }
    fclose(v); fclose(a);
    return 0;
}
