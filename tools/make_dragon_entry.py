"""Builds the Dragon dashboard shortcut XBE for Tooltime-X from an existing Dragon shortcut stub.
usage: make_dragon_entry.py stub.xbe out.xbe
The stub is any Dragon 'Homebrew' entry default.xbe; this swaps the launch path and the title name."""
import struct, sys
NEW_PATH = b"F:\Homebrew\Tooltime-X\default.xbe"
NEW_NAME = "Tooltime X"
d = bytearray(open(sys.argv[1], 'rb').read())
i = d.find(b"F:\Homebrew\\")
assert i > 0, "no launch path found in stub"
j = d.index(b"\0", i)
assert len(NEW_PATH) <= j - i, "new path longer than the stub's field"
d[i:j] = NEW_PATH + b"\0" * (j - i - len(NEW_PATH))
base = struct.unpack_from('<I', d, 0x104)[0]
cert = struct.unpack_from('<I', d, 0x118)[0] - base
name = NEW_NAME.encode('utf-16le')
d[cert + 12:cert + 12 + 80] = name + b"\0" * (80 - len(name))
open(sys.argv[2], 'wb').write(d)
print("old path field", j - i, "bytes; wrote", NEW_PATH.decode(), "and title", NEW_NAME)
