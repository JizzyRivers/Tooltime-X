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

video goes out 4:3 (pillarboxed on 720p, 480 if ur not on hd). audio is resampled 32k to 48k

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

## timing overlay

on by default, top left. click the left stick to hide it. it shows per frame cost averaged over 60 frames, split into cpu / ppu / apu, how many emulated fps ur really getting (should sit at 60), and how much of the 16.6 ms budget is used. the same numbers go to `E:\UDATA\54540001\tt.log` every second. if speed is under 60 on a real box, send me that line

## testing without a console

`tools/build_host.sh` builds a headless pc harness (needs clang, msys2 has one). it runs the core, dumps frames as ppm and the audio as raw s16. `tools/ppm2png.py` makes them viewable, `tools/xemu_shot.ps1` boots the iso in xemu and screenshots it. thats how all of this got debugged, i never had to leave the desk

```
tools/host_test.exe baserom.sfc 1800 out/host/f out/host/a.raw 400:1000:4
```
that runs 1800 frames and taps start at frame 400 for 4 frames (`frame:hexmask:length`)

## status

* boots, plays the logo, title, tool time set and the levels in xemu. sprites, transparency and music all work
* **real console is untested.** xemu runs the xbox cpu at pc speed so the frame times in the log (7-10 ms of a 16.6 ms budget there) mean nothing for a 733 mhz pentium 3. if its too slow the ppu and dsp are where to look
* only tested with this one game. other lorom games might work, might not, im not promising anything
* not done: offset-per-tile (modes 2 and 4), mosaic, hi-res modes 5 and 6, cycle exact spc / dsp timing, save ram (this game has none so it doesnt matter here)

## legal ish

unofficial fan project, nothing from the game is in this repo. home improvement is not mine, its touchstone / absolute entertainment / whoever owns it now. the core is written from scratch, no emulator code copied
