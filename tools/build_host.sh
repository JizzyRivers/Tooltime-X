#!/bin/sh
# builds the headless host harness with MSYS2 clang (gcc there has no cc1)
cd "$(dirname "$0")/.."
/c/msys64/mingw64/bin/clang.exe -O2 -Wall -Wno-unused -Wno-parentheses -Wno-misleading-indentation -o tools/host_test.exe tools/host_test.c src/snes/snes.c src/snes/cpu.c src/snes/ppu.c src/snes/apu.c
