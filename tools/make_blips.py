#!/usr/bin/env python3
"""Draw the markers of the map from the Maki icons in tools/blips (needs rsvg-convert, NumPy and Pillow).

Writes main/blips.h. tools/make_blips.py of the phone app draws the same signs for the phone.
"""
import io
import re
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
# In the order of map.c, mvt.c and the phone app: the later ones are more important. The home is not in the tiles.
BLIPS = [("parking", "parking", "5B6EA8"), ("school", "school", "8E6BD8"), ("shop", "shop", "C060D0"), ("sight", "attraction", "E0559A"),
         ("bar", "bar", "B0489E"), ("cafe", "cafe", "B9774A"), ("food", "restaurant", "F2703C"), ("lodging", "lodging", "5F7BEA"),
         ("car", "car-repair", "7A8394"), ("grocery", "grocery", "3FA66B"), ("pharmacy", "pharmacy", "20A79B"),
         ("fire", "fire-station", "D9453A"), ("fuel", "fuel", "F09A20"), ("charge", "charging-station", "12A5B8"),
         ("tesla", "T", "E0203C"), ("police", "police", "2F6BFF"),
         ("hospital", "hospital", "F03A52"), ("bank", "$", "1FB866"), ("home", "home", "FF3FA4")]
GLYPH = 20  # pixels


def sign(icon, size):
    """The sign as alpha values, size x size."""
    if len(icon) == 1:  # a letter; the bank of Maki is a bank note, hard to read when small
        big = Image.new("L", (size * 8, size * 8))
        font = ImageFont.truetype(str(ROOT / "tools/fonts/LilitaOne-Regular.ttf"), size * 8)
        ImageDraw.Draw(big).text((size * 4, size * 4), icon, 255, font, "mm")
        return big.resize((size, size), Image.LANCZOS)
    png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), str(ROOT / f"tools/blips/{icon}.svg")], check=True, capture_output=True).stdout
    return Image.open(io.BytesIO(png)).convert("RGBA").getchannel("A")


lines = ["// Made by tools/make_blips.py from the Maki icons (CC0) and the font Lilita One. Do not edit.", "#pragma once", "#include <stdint.h>",
         f"#define BLIP_SIZE {GLYPH}", f"#define BLIPS {len(BLIPS)}",
         "enum { " + ", ".join(f"BLIP_{n.upper()}" for n, _, _ in BLIPS) + " };",
         "static const uint16_t blip_colors[BLIPS] = { // RGB565",
         "    " + ", ".join(f"0x{(int(c[:2], 16) >> 3 << 11) | (int(c[2:4], 16) >> 2 << 5) | int(c[4:], 16) >> 3:04X}" for _, _, c in BLIPS) + "};",
         "static const uint8_t blip_signs[BLIPS][BLIP_SIZE * BLIP_SIZE] = { // alpha"]
for name, icon, color in BLIPS:
    values = ",".join(str(v) for v in np.asarray(sign(icon, GLYPH)).ravel())
    lines.append("    {" + "\n     ".join(re.findall(r".{1,150}(?:,|$)", values)) + "},")
(ROOT / "main/blips.h").write_text("\n".join(lines) + "\n};\n")
