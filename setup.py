#!/usr/bin/env python3
"""Tooltime-X: baserom.sfc -> out/Release/XISO/Tooltime-X.iso

Checks the ROM (Home Improvement: Power Tool Pursuit, SNES, US), puts it where the disc image
picks it up (data/rom.sfc), and runs the RXDK build. The ROM is never committed or shipped
by this project; the ISO contains your own copy, so keep the ISO to yourself.
"""
import argparse, hashlib, os, shutil, subprocess, sys, zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))
RXDK_CLI = r"C:\ProgramData\RXDK\tools\Rxdk.Cli.exe"
KNOWN_SHA1 = {"6675e639623eb8add706d56d9733e8ca776b77d4": "Home Improvement (U)"}


def load_rom(path):
    if path.lower().endswith(".zip"):
        with zipfile.ZipFile(path) as z:
            names = [n for n in z.namelist() if n.lower().endswith((".sfc", ".smc"))]
            if not names:
                sys.exit("no .sfc/.smc inside " + path)
            data = z.read(names[0])
    else:
        data = open(path, "rb").read()
    if len(data) % 1024 == 512:           # copier header
        data = data[512:]
    return data


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", default=os.path.join(ROOT, "baserom.sfc"))
    ap.add_argument("--check", action="store_true", help="only verify the ROM")
    ap.add_argument("--skip-build", action="store_true")
    a = ap.parse_args()

    if not os.path.exists(a.rom):
        sys.exit("ROM not found: %s\nPut your Home Improvement (US) ROM next to this script as baserom.sfc." % a.rom)
    rom = load_rom(a.rom)
    sha = hashlib.sha1(rom).hexdigest()
    hdr = rom[0x7FC0:0x7FC0 + 21]
    print("rom: %d bytes, sha1 %s (%s)" % (len(rom), sha, KNOWN_SHA1.get(sha, "unknown dump")))
    if hdr[:15] != b"HOME IMPROVEMEN":
        sys.exit("this is not the Home Improvement LoROM header (found %r)" % hdr)
    if a.check:
        return
    os.makedirs(os.path.join(ROOT, "data"), exist_ok=True)
    open(os.path.join(ROOT, "data", "rom.sfc"), "wb").write(rom)
    if a.skip_build:
        return
    if not os.path.exists(RXDK_CLI):
        sys.exit("RXDK not installed (%s missing). Install RXDK first." % RXDK_CLI)
    r = subprocess.call([RXDK_CLI, "build", "--project-root", ROOT, "--configuration", "Release"])
    if r:
        sys.exit("RXDK build failed (%d)" % r)
    iso = os.path.join(ROOT, "out", "Release", "XISO", "Tooltime-X.iso")
    print("done:", iso if os.path.exists(iso) else "(build finished, ISO not at the usual path - look under out\Release)")


if __name__ == "__main__":
    main()
