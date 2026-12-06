# tooltime-x

home improvement (snes, 1994) on the original xbox. yes the tim allen one. yes on a 2001 console. no i dont know why either

built with the [rxdk](https://github.com/Team-Resurgent/RXDK-VS20XX), one command from ur rom to an iso, same flow as the other -x ports (conker-x, the-last-stand-x)

**no game data in here.** u need ur own rom, us release, 1.5 mb, plain lorom:

| version | sha-1 |
| --- | --- |
| home improvement (u) | `6675e639623eb8add706d56d9733e8ca776b77d4` |

## what it actually is

not a recomp, not a rewrite. its a small snes core written from scratch in plain c that runs ur rom, with a thin xbox layer on top. the core is the whole point, the xbox bit is like 250 lines

* `src/snes/cpu.c` the 65816, per access master clock timing so nmi / irq / dma land where the game expects
* `src/snes/ppu.c` scanline renderer. modes 0-4 and 7, sprites, windows, colour math (the see through trees in the jungle level are that)
* `src/snes/apu.c` spc700 + dsp. runs the real boot rom handshake, brr, adsr/gain, echo, noise, pitch mod
* `src/snes/snes.c` memory map, dma + hdma, joypad, multiply / divide, the frame scheduler
* `src/main.c` the rxdk host: d3d8 draws the frame, xinput is the pad, directsound plays the dsp output

video goes out at a whole number scale (3x on 720p, 2x on 480) so every pixel is the same size, click the right stick for smooth 4:3 instead. one emulated frame per screen refresh, locked to vsync, triple buffered. audio is resampled 32k to 48k and follows the real refresh rate

## build it

need windows, python 3, and the rxdk installed (`C:\ProgramData\RXDK`)

1. put ur rom next to `build.bat` named `baserom.sfc` (a .zip works too with `--rom`)
2. run `build.bat` (or `python setup.py`)
3. out comes `out/Release/XISO/Tooltime-X.iso`

`python setup.py --check` just verifies the rom without building. **the iso has ur rom inside it so dont share it**

## controls

| xbox | snes |
| --- | --- |
| a | b |
| x | y |
| b | a |
| y | x |
| left trigger / white | l |
| right trigger / black | r |
| start / back | start / select |
| d-pad or left stick | d-pad |
| click left stick | timing overlay on / off |
| click right stick | pixel perfect / smooth scaling |

## timing overlay

on by default, top left. click the left stick to hide it. it shows per frame cost averaged over 60 frames, split into cpu / ppu / apu, how many emulated fps ur really getting (should sit at 60), how much of the 16.6 ms budget is used, how long the draw takes, and a split of the ppu into bg / sprites / compose / final. the same numbers go to `E:\UDATA\54540001\tt.log` every second. if speed is under 60 on a real box, send me that line

## testing without a console

`tools/build_host.sh` builds a headless pc harness (needs clang, msys2 has one). it runs the core, dumps frames as ppm and the audio as raw s16. `tools/ppm2png.py` makes them viewable, `tools/xemu_shot.ps1` boots the iso in xemu and screenshots it. thats how all of this got debugged, i never had to leave the desk

```
tools/host_test.exe baserom.sfc 1800 out/host/f out/host/a.raw 400:1000:4
```
that runs 1800 frames and taps start at frame 400 for 4 frames (`frame:hexmask:length`)

## status

* plays the whole game on a real xbox at a steady 60, smooth scrolling, sound works. about 12 ms of the 16.6 ms budget per frame on a 733 mhz pentium 3
* the judder i chased for ages wasnt timing at all, it was a bug in the bg scroll register. the low 3 bits come from the previous write and i masked the value to 10 bits too early, so every other 2 px step got lost and the background wobbled back and forth. if ur core scrolls weird check that first
* only tested with this one game. other lorom games might work, might not, im not promising anything
* not done: offset-per-tile (modes 2 and 4), mosaic, hi-res modes 5 and 6, cycle exact spc / dsp timing, save ram (this game has none so it doesnt matter here)

## legal ish

unofficial fan project, nothing from the game is in this repo. home improvement is not mine, its touchstone / absolute entertainment / whoever owns it now. the core is written from scratch, no emulator code copied
