#!/usr/bin/env python3
"""Join the pictures of main/art.h for the "art" partition: pack_art.py out.bin. The build calls it."""
import re
import sys
from pathlib import Path

ROOM = 466 * 466 * 2
main = Path(__file__).resolve().parent.parent / "main"
with open(sys.argv[1], "wb") as out:
    for name, w, h in re.findall(r"^ +X\((\w+), +(\d+), +(\d+)\)", (main / "art.h").read_text(), re.M):
        pixels = (main / f"assets/{name}.rgb565").read_bytes()
        assert len(pixels) == int(w) * int(h) * 2 <= ROOM, name
        out.write(pixels.ljust(ROOM, b"\0"))
