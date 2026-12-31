#!/usr/bin/python3
"""Render the car on the map, the Mustang of make_art.py seen from above: main/mustang.h.

make_car.py [mustang.png]   (also the picture for the phone apps)
"""
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

import make_art as art

W, H = 32, 62  # pixels on the gauge, with the rim

# On black and on white: the difference shows where the car covers the background
pictures = []
for ground in "000000", "FFFFFF":
    art.comic = lambda: art.flat(ground)
    pictures.append(art.car())
black, white = pictures
cover = np.clip((1 - (white - black).mean(-1) - 0.93) / 0.07, 0, 1)  # without the shadow and the dark spot below the car
size, middle = art.S * 256, art.S * 233
box = (middle - size // 2, middle - size // 2, middle + size // 2, middle + size // 2)
color = Image.fromarray((np.clip(black, 0, 1) * 255).astype(np.uint8)).crop(box)
mask = Image.fromarray((cover * 255).astype(np.uint8)).crop(box)


def grown(by):
    return mask.filter(ImageFilter.GaussianBlur(by)).point(lambda v: min(255, max(0, (v - 20) * 6)))


big = Image.new("RGBA", mask.size)
big.paste((10, 6, 20, 255), mask=grown(24))   # a dark line around a light one: one of them stands out on each map
big.paste((255, 250, 240, 255), mask=grown(14))
big.paste(color, mask=mask)
if len(sys.argv) > 1:
    big.resize((256, 256), Image.LANCZOS).save(sys.argv[1], optimize=True)

tight = big.crop(big.getbbox())
wide = round(tight.height * W / H)
small = Image.new("RGBA", (wide, tight.height))
small.paste(tight, ((wide - tight.width) // 2, 0))
small = np.asarray(small.resize((W, H), Image.LANCZOS)).astype(int)
r, g, b, alpha = small.reshape(-1, 4).T


def rows(name, kind, values):
    return f"static const {kind} {name}[MUSTANG_WIDTH * MUSTANG_HEIGHT] = {{\n    " + "\n    ".join(re.findall(r".{1,150}(?:,|$)", ",".join(values))) + "};\n"


(Path(__file__).resolve().parent.parent / "main/mustang.h").write_text(
    "// Made by tools/make_car.py. Do not edit.\n#pragma once\n#include <stdint.h>\n"
    f"#define MUSTANG_WIDTH {W}\n#define MUSTANG_HEIGHT {H}\n"
    + rows("mustang_colors", "uint16_t", [f"0x{v:04X}" for v in r >> 3 << 11 | g >> 2 << 5 | b >> 3]) + rows("mustang_alpha", "uint8_t", map(str, alpha)))
