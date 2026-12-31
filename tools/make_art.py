#!/usr/bin/python3
"""Render the 466 x 466 face backgrounds into main/assets. main/art.h lists them for the program.

make_art.py [name ...] [--png folder]   (default: all pictures)
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

N, S = 466, 3                       # output size, supersampling
y, x = np.mgrid[0:N * S, 0:N * S].astype(np.float32) / S
u = x[0]
rad = np.hypot(x - N / 2, y - N / 2)    # polar coordinates about the screen center
ang = np.arctan2(y - N / 2, x - N / 2)


def rgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], np.float32) / 255


def smooth(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def mix(a, b, t):
    return a + (b - a) * t[..., None]


def noise(px, py, seed):
    """Value noise in 0..1 with unit cells."""
    table = np.random.default_rng(seed).random((256, 256), np.float32)
    ix, iy = np.floor(px).astype(int), np.floor(py).astype(int)
    fx, fy = px - ix, py - iy
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    at = lambda i, j: table[(iy + j) % 256, (ix + i) % 256]
    return (at(0, 0) * (1 - fx) + at(1, 0) * fx) * (1 - fy) + (at(0, 1) * (1 - fx) + at(1, 1) * fx) * fy


def fractal(px, py, seed, octaves=5):
    total = sum(noise(px * 2 ** k, py * 2 ** k, seed + k) / 2 ** k for k in range(octaves))
    return total / sum(1 / 2 ** k for k in range(octaves))


def moonrise():
    MOON = (233.0, 144.0, 92.0)         # center x, center y, radius
    WATER = 286.0                       # shoreline
    rng = np.random.default_rng(7)

    # Sky
    stops = [(0, "050720"), (120, "12143F"), (205, "34306E"), (255, "8A5583"), (WATER, "E39A86")]
    sky = np.stack([np.interp(y, [s[0] for s in stops], [rgb(s[1])[c] for s in stops]) for c in range(3)], -1)
    cloud = smooth(0.5, 0.8, fractal(x / 90, y / 14, 40)) * smooth(130, 230, y)
    img = mix(sky, rgb("F3B7A0"), cloud * 0.35)
    for _ in range(150):
        sx, sy = rng.uniform(0, N), rng.uniform(0, 215)
        size, power = rng.choice([0.55, 0.8, 1.25], p=[0.62, 0.3, 0.08]), rng.uniform(0.35, 1)
        j0, j1 = int(max(sy - 5, 0) * S), int((sy + 5) * S)
        i0, i1 = int(max(sx - 5, 0) * S), int((sx + 5) * S)
        d2 = (x[j0:j1, i0:i1] - sx) ** 2 + (y[j0:j1, i0:i1] - sy) ** 2
        img[j0:j1, i0:i1] += (np.exp(-d2 / size ** 2) * power * (1 - sy / 260))[..., None] * rgb("E8EEFF")

    # Moon: glow, soft dark plains, small craters, darker limb
    mx, my, mr = MOON
    r = np.hypot(x - mx, y - my)
    img += (0.42 * np.exp(-np.clip(r - mr, 0, None) / 17) + 0.16 * np.exp(-np.clip(r - mr, 0, None) / 55))[..., None] * rgb("FFDDB0")
    plains = smooth(0.48, 0.66, fractal(x / 46, y / 46, 90, 4))
    grain = fractal(x / 9, y / 9, 120, 4) - 0.5
    light = 1 - 0.13 * plains + 0.10 * grain
    for _ in range(26):
        a, q = rng.uniform(0, 2 * np.pi), mr * np.sqrt(rng.uniform(0.05, 0.9))
        cr = rng.uniform(2, 7)
        dx, dy = x - mx - q * np.cos(a), y - my - q * np.sin(a)
        d = np.hypot(dx, dy) / cr
        light += 0.05 * np.exp(-((d - 1) / 0.25) ** 2) * (dx + dy) / (cr * 1.4) - 0.035 * smooth(1, 0.6, d)
    limb = np.sqrt(np.clip(1 - (r / mr) ** 2, 0, 1))
    light *= 0.80 + 0.20 * limb ** 0.6
    moon = mix(np.broadcast_to(rgb("F0C79A"), img.shape), rgb("FFF3DC"), np.clip(limb * 1.1, 0, 1)) * light[..., None]
    img = mix(img, moon, smooth(mr + 0.6, mr - 0.6, r))

    # Ridges, far to near: (base height, relief, cell width, color, haze color)
    for k, (top, relief, cell, color, haze) in enumerate([
            (246, 34, 60, "6A5488", "C08A98"), (262, 34, 42, "453C70", "8C6A8C")]):
        edge = top - relief * (fractal(u / cell, u * 0 + 3.3 * k, 200 + 10 * k, 6) - 0.5) * 2
        side = 14 * smooth(60, 200, np.abs(u - mx))     # higher toward the rim
        edge = edge - side
        body = mix(np.broadcast_to(rgb(color), img.shape), rgb(haze), smooth(0, 46, y - edge))
        img = mix(img, body, smooth(-0.5, 0.5, y - edge))

    # Main peak: concave slopes, ribs lit from the upper left, jagged snow line
    peak, height = 212.0, 78.0
    dist = np.abs(u - mx - 2)
    edge = peak + height * (1 - np.exp(-np.clip(dist - 7, 0, None) / 62)) + 3.2 * (fractal(u / 9, u * 0, 300, 4) - 0.5) * smooth(0, 14, dist)
    depth = y - edge
    ribs = fractal((x - mx) / (3 + 0.16 * np.clip(y - peak, 0, None)) , y / 34, 320, 4) - 0.5
    facing = np.tanh(-(x - mx - 2) / 16 - ribs * 5) * 0.5 + 0.5
    rock = mix(np.broadcast_to(rgb("1C1B42"), img.shape), rgb("5A4A7C"), facing)
    snow = mix(np.broadcast_to(rgb("8D93C6"), img.shape), rgb("FFF6EC"), facing)
    line = peak + 25 + 30 * (fractal(x / 7, x * 0, 340, 3) - 0.5) + 9 * ribs
    body = mix(rock, snow, smooth(1.5, -1.5, y - line))
    body = mix(body, rgb("7A5F8C"), 0.55 * smooth(WATER - 34, WATER, y))
    img = mix(img, body, smooth(-0.5, 0.5, depth))

    # Mist at the foot, then pines along the shore
    mist = np.exp(-((y - 270) / 9) ** 2) * (0.35 + 0.5 * fractal(x / 60, y / 9, 360))
    img = mix(img, rgb("D9A6A8"), np.clip(mist, 0, 1) * 0.6)
    tree_top = np.full_like(u, WATER - 5)
    for tx in np.arange(-4, N + 4, 4.6):
        tx += rng.uniform(-1.6, 1.6)
        h = rng.uniform(7, 14) + 12 * smooth(90, 220, abs(tx - mx))
        w = h * 0.27
        q = np.abs(u - tx) / w
        saw = 1 - q - 0.10 * ((q * 4) % 1)              # stepped branches
        tree_top = np.minimum(tree_top, np.where(q < 1, WATER - 4 - h * saw, WATER))
    img = mix(img, rgb("0A0B22"), smooth(-0.4, 0.4, y - tree_top))

    # Lake: dark mirror of the scene with ripples and a streak of moonlight
    row = np.clip(2 * WATER - y - 2 * (fractal(x / 26, y / 2.2, 400, 3) - 0.5) * smooth(WATER, 400, y) * 12, 0, N - 1)
    mirror = img[(row * S).astype(int), np.arange(N * S)[None, :].repeat(N * S, 0)]
    lake = mirror * 0.42 * np.exp(-np.clip(y - WATER, 0, None) / 95)[..., None]
    sparkle = smooth(0.60, 0.80, fractal(x / 15, y / 2.0, 420, 3))
    path = np.exp(-((x - mx) / (26 + 0.30 * np.clip(y - WATER, 0, None))) ** 2)
    lake += (sparkle * path * 0.55 * smooth(465, 330, y))[..., None] * rgb("FFD9A8")
    img = np.where((y > WATER)[..., None], lake, img)
    return img


def flat(color):
    return np.broadcast_to(rgb(color), (N * S, N * S, 3)).copy()


def band(r0, r1, soft=0.5):
    """Mask of the ring between two radii."""
    return smooth(r0 - soft, r0 + soft, rad) * smooth(r1 + soft, r1 - soft, rad)


def metal(r0, r1, dark, bright):
    """Color and mask of a round metal ring, lit from the upper left."""
    shine = 0.5 + 0.5 * np.cos(2 * (ang + 2.2)) * 0.7 + 0.15 * np.cos(ang + 2.2)
    bevel = np.sin(np.pi * np.clip((rad - r0) / (r1 - r0), 0, 1))
    return mix(flat(dark), rgb(bright), np.clip(shine * bevel, 0, 1)), band(r0, r1)


def carbon():
    """Carbon-fiber twill, a recessed dial, red light from below."""
    c = 7.0
    i, j = np.floor(x / c), np.floor(y / c)
    across = ((i + j) % 4) < 2
    fibre = np.where(across, np.sin(np.pi * (y / c - j)), np.sin(np.pi * (x / c - i)))
    threads = 0.88 + 0.12 * np.sin(2 * np.pi * np.where(across, y, x) * 1.1)
    v = (0.035 + np.where(across, 0.125, 0.07) * fibre) * threads
    v *= 0.55 + 0.9 * np.exp(-((x + y - 330) / 130) ** 2)           # sheen from the upper left
    img = v[..., None] * rgb("DDE6F5")
    img += (0.55 * np.exp(-((y - 440) / 75) ** 2) * np.exp(-((x - 233) / 150) ** 2))[..., None] * rgb("D0101C") * (0.35 + 5 * v[..., None])
    img *= (1 - 0.62 * np.exp(-((y - 205) / 62) ** 2 - ((x - 233) / 125) ** 2))[..., None]   # calm area behind the speed
    img = mix(img, rgb("050609"), band(179, 233) * smooth(395, 330, y))
    for r0, r1 in ((176, 179.5), (201.5, 204)):
        color, mask = metal(r0, r1, "15181F", "C9D3E6")
        img = mix(img, color, mask * smooth(372, 300, y))
    color, mask = metal(228.5, 233, "20242E", "F2F6FF")
    return mix(img, color, mask)


def comic():
    """Sunburst with halftone dots."""
    rays = smooth(-0.12, 0.12, np.sin(ang * 14 + 0.25))
    img = mix(flat("10242E"), rgb("1B4250"), rays * smooth(20, 200, rad))
    img = mix(img, rgb("2A6272"), 0.55 * np.exp(-(rad / 105) ** 2))
    c = 9.0                                                         # dots on a grid turned by 45 degrees
    p, q = (x + y) / 1.4142 / c, (x - y) / 1.4142 / c
    d = np.hypot(p - np.round(p), q - np.round(q))
    size = 0.52 * smooth(110, 235, rad)
    img = mix(img, rgb("0A171E"), 0.75 * smooth(size + 0.06, size - 0.06, d))
    return img * (1 - 0.35 * smooth(150, 233, rad))[..., None]


def shape(points, blur=0.0):
    """Mask of a polygon in screen pixels."""
    m = Image.new("L", (N * S, N * S))
    ImageDraw.Draw(m).polygon([(px * S, py * S) for px, py in points], fill=255)
    if blur:
        m = m.filter(ImageFilter.GaussianBlur(blur * S))
    return np.asarray(m, np.float32) / 255


def pair(points, blur=0.0):
    """The polygon and its mirror image about the car's center line."""
    return np.maximum(shape(points, blur), shape([(2 * 233 - px, py) for px, py in points], blur))


def car():
    """The comic background with a Mustang coupe seen from above, nose up."""
    img = comic()
    img = mix(img, rgb("0C1C24"), 0.55 * smooth(150, 60, np.hypot((x - 233) * 1.5, (y - 234) * 0.9)))
    ys = [116, 124, 134, 150, 172, 205, 240, 272, 300, 322, 338, 350]
    hw = [33, 38, 42, 45.5, 46, 42.5, 43, 47.5, 47.5, 45.5, 42.5, 38]
    half = np.interp(y[:, 0], ys, hw)
    half = np.convolve(np.pad(half, 6 * S, mode="edge"), np.ones(12 * S + 1) / (12 * S + 1), "valid")[:, None]
    off = np.abs(x - 233)
    bow = (off / half) ** 2                                         # curved bumpers
    body = smooth(0.5, -0.5, off - half) * smooth(-0.5, 0.5, y - 119 - 9 * bow) * smooth(0.5, -0.5, y - 348 + 6 * bow)
    shadow = Image.fromarray((body * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(7 * S))
    shadow = np.roll(np.asarray(shadow, np.float32) / 255, (7 * S, 6 * S), (0, 1))
    img = mix(img, rgb("03070A"), 0.8 * shadow)
    img = mix(img, rgb("0B0D10"), pair([(182.5, 144), (194, 142), (194, 178), (182.5, 176)]))   # wheels
    img = mix(img, rgb("0B0D10"), pair([(181.5, 272), (194, 270), (194, 308), (181.5, 306)]))
    img = mix(img, rgb("D9471A"), pair([(191, 203), (179, 206), (177, 212), (190, 211)]))       # mirrors

    # Paint: darker flanks, a highlight along the left shoulder, nose and tail roll-off
    s = (x - 233) / np.maximum(half, 1)
    lit = 1.02 - 0.50 * np.abs(s) ** 3.5 + 0.20 * np.exp(-((s + 0.62) / 0.13) ** 2) - 0.10 * np.exp(-((s - 0.70) / 0.12) ** 2)
    lit *= 0.70 + 0.30 * smooth(120, 142, y) * smooth(347, 326, y)
    paint = np.clip(flat("F4602A") * lit[..., None], 0, 1)
    stripe = smooth(0.4, -0.4, np.abs(off - 9) - 5.0)
    paint = mix(paint, np.clip(rgb("FFF6E4") * lit[..., None], 0, 1), stripe)
    img = mix(img, paint, body)

    line = rgb("5A1A08")
    img = mix(img, line, 0.7 * pair([(212, 132), (213.2, 132), (204.2, 184), (203, 184)]))      # hood creases
    img = mix(img, rgb("17090A"), 0.9 * pair([(206, 156), (213, 154), (212, 170), (206, 171)])) # vents
    img = mix(img, line, 0.7 * shape([(196, 324), (270, 324), (270, 325.4), (196, 325.4)]))     # trunk lid
    img = mix(img, rgb("7A2A10"), 0.7 * pair([(190.4, 214), (198, 216), (198, 217.2), (190.4, 215.2)]))
    img = mix(img, rgb("7A2A10"), 0.7 * pair([(190.4, 258), (198, 256), (198, 257.2), (190.4, 259.2)]))

    # Glass with a sky reflection; the roof between
    glass = np.maximum.reduce([
        shape([(197, 192), (215, 186), (251, 186), (269, 192), (262, 214), (204, 214)]),
        shape([(205, 262), (261, 262), (266, 292), (250, 298), (216, 298), (200, 292)]),
        pair([(195.5, 197), (201.5, 216), (201.5, 260), (197, 286), (193.5, 262), (193.0, 216)])])
    reflect = 0.5 + 0.5 * np.sin((x * 0.8 + y) / 11)
    img = mix(img, mix(flat("0A1016"), rgb("4F7C92"), 0.55 * smooth(0.55, 1, reflect)), glass)
    img = mix(img, rgb("FFC9A8"), 0.5 * shape([(206, 216), (208, 216), (208, 260), (206, 260)], 0.6))

    # Lamps
    img = mix(img, rgb("FFFBE0"), pair([(199, 131), (212, 125), (214, 128), (200, 138)]))
    img = mix(img, rgb("FFFBE0"), 0.35 * pair([(196, 124), (214, 112), (216, 124), (200, 136)], 4))
    img = mix(img, rgb("12080A"), shape([(204, 337), (262, 337), (259, 344), (207, 344)]))
    for k in range(3):                                              # three-bar tail lamps
        img = mix(img, rgb("FF2A2A"), pair([(207 + k * 5, 337.6), (210.4 + k * 5, 337.6), (211 + k * 5, 343.4), (207.8 + k * 5, 343.4)]))
    img += (0.30 * pair([(204, 338), (222, 338), (222, 346), (206, 346)], 5))[..., None] * rgb("FF2020")
    return img


def instrument():
    """Machined G-meter face: 1 g is 176 pixels from the center."""
    grain = fractal(rad * 1.6, ang * 0 + 2, 500, 3) - 0.5
    img = mix(flat("1A2130"), rgb("05070C"), smooth(0, 200, rad)) * (1 + 0.35 * grain)[..., None]
    img += (0.07 * np.abs(np.cos(ang + 0.8)) ** 10)[..., None] * rgb("9FC0FF")
    for r, color in ((44, "2FBF71"), (88, "4E86FF"), (132, "F0A030"), (176, "FF4040")):
        img = mix(img, rgb(color), 0.10 * np.exp(-np.clip(r - rad, 0, None) / 9) * (rad < r))
        img = mix(img, rgb(color), 0.75 * band(r - 0.7, r + 0.7))
    cross = np.minimum(np.abs(x - 233), np.abs(y - 233))
    img = mix(img, rgb("6F86B5"), 0.55 * smooth(1.0, 0.2, cross) * smooth(176, 170, rad))
    deg = np.degrees(ang) % 5
    near = np.minimum(deg, 5 - deg) * np.pi / 180 * rad
    img = mix(img, rgb("AFC2E8"), 0.7 * smooth(1.0, 0.3, near) * band(179, 185))
    img = mix(img, rgb("FFE600"), 0.22 * np.exp(-np.abs(rad - 202) / 9))
    color, mask = metal(190, 212, "B87900", "FFF46A")
    img = mix(img, color, mask)
    img = mix(img, rgb("06070A"), smooth(212, 214, rad))
    color, mask = metal(226, 233, "181C25", "9AA6BD")
    return mix(img, color, mask)


def city():
    """City lights out of focus, darker in the middle for text."""
    r = np.random.default_rng(21)
    img = mix(flat("131A3A"), rgb("2A1D4C"), smooth(120, 466, y))
    for _ in range(95):
        low = r.random() < 0.62
        cx, cy = r.uniform(0, N), r.normal(425, 38) if low else r.normal(38, 34)
        size, power = r.uniform(9, 30), r.uniform(0.10, 0.34)
        color = rgb(r.choice(["FFB04A", "FF7A3A", "FF3B4A", "4AA0FF", "7C5CFF", "FFE0B0"]))
        d = np.hypot(x - cx, y - cy)
        disc = smooth(size + 1.2, size - 1.2, d) * (0.72 + 0.28 * smooth(size * 0.7, size, d))
        img += (disc * power)[..., None] * color
    img *= (0.30 + 0.70 * smooth(90, 215, np.abs(y - 228)))[..., None]
    color, mask = metal(229, 233, "151824", "7F8BB0")
    return mix(img, color, mask)


def watch():
    """Blue sunray dial with polished markers."""
    rays = noise(ang * 150 / np.pi + 150, ang * 0, 600) * 0.6 + noise(ang * 420 / np.pi + 420, ang * 0, 610) * 0.4
    sheen = np.abs(np.cos(ang + 0.95)) ** 5 + 0.45 * np.abs(np.cos(ang - 0.65)) ** 9
    v = 0.16 + 0.62 * sheen * (0.72 + 0.56 * rays) * smooth(6, 60, rad)
    img = mix(flat("030A22"), rgb("2F6FD8"), np.clip(v, 0, 1))
    img *= (1 - 0.72 * smooth(120, 226, rad))[..., None]
    groove = 0.5 + 0.5 * np.sin(rad * 2 * np.pi / 2.6)
    img *= (1 - 0.30 * groove * (rad < 62))[..., None]              # small engraved center
    for k in range(60):
        a = np.radians(k * 6)
        along, side = (x - 233) * np.cos(a) + (y - 233) * np.sin(a), -(x - 233) * np.sin(a) + (y - 233) * np.cos(a)
        r0, w = (200, 3.6) if k % 5 == 0 else (213, 0.9)
        m = smooth(0.5, -0.5, np.abs(side) - w) * smooth(r0 - 0.5, r0 + 0.5, along) * smooth(224.5, 223.5, along)
        if k % 5 == 0:
            drop = smooth(2.5, -1.5, np.abs(side - 1.5) - w) * smooth(r0 - 2, r0 + 2, along) * smooth(227, 223, along)
            img = mix(img, rgb("01040E"), 0.6 * drop)
            hot = k % 15 == 0
            face = mix(flat("8E1220" if hot else "8A97B5"), rgb("FF6070" if hot else "FFFFFF"), smooth(0.4, -0.4, side))
            img = mix(img, face, m)
        else:
            img = mix(img, rgb("BCD2FF"), 0.8 * m)
    # Window for the digital time
    dx, dy = np.maximum(np.abs(x - 233) - 34, 0), np.maximum(np.abs(y - 318) - 8, 0)
    edge = np.hypot(dx, dy)
    img = mix(img, rgb("9FB0D0"), smooth(9.8, 9.0, edge))
    img = mix(img, rgb("04081A"), smooth(8.2, 7.4, edge))
    color, mask = metal(227, 233, "1A2130", "E6EEFF")
    return mix(img, color, mask)


def palm(m, base, top, bend, size, r):
    """Draw a palm silhouette into a mask that is S times the screen size."""
    d = ImageDraw.Draw(m)
    (x0, y0), (x1, y1) = base, top
    for i in range(121):                                            # trunk
        t = i / 120
        px = (1 - t) ** 2 * x0 + 2 * t * (1 - t) * (x0 + bend) + t * t * x1
        py = (1 - t) ** 2 * y0 + 2 * t * (1 - t) * (y0 + y1) / 2 + t * t * y1
        w = (4.6 - 2.4 * t + 0.35 * (i % 6 == 0)) * size / 70
        d.ellipse([(px - w) * S, (py - w) * S, (px + w) * S, (py + w) * S], fill=255)
    for a in np.radians([-200, -176, -152, -124, -92, -58, -30, -5, 20]):    # fronds
        a += r.uniform(-0.12, 0.12)
        length = size * r.uniform(0.8, 1.15)
        droop = size * r.uniform(0.38, 0.55)
        px, py, before = x1, y1, None
        for i in range(61):
            t = i / 60
            px, py = x1 + np.cos(a) * length * t, y1 + np.sin(a) * length * t * 0.85 + droop * t * t
            if before:
                d.line([before[0] * S, before[1] * S, px * S, py * S], fill=255, width=int(2.0 * S * (1.1 - t)) + 1)
                along = np.arctan2(py - before[1], px - before[0])
                leaf = size * 0.21 * np.sin(np.pi * min(1, 0.18 + t * 0.8)) + 1
                for side in (-1, 1) if i % 3 == 0 else ():
                    b = along + side * 0.7
                    d.line([px * S, py * S, (px + np.cos(b) * leaf) * S, (py + np.sin(b) * leaf + leaf * 0.3) * S], fill=255, width=S + 2)
            before = (px, py)


def vice():
    """Neon sunset over the ocean, with a skyline and palms."""
    r = np.random.default_rng(6)
    sea = 296.0
    stops = [(0, "1A0B3B"), (90, "5A1A78"), (165, "D93A92"), (225, "FF6F7D"), (270, "FFA765"), (sea, "FFD98A")]
    def sky(h):
        return np.stack([np.interp(h, [s[0] for s in stops], [rgb(s[1])[c] for s in stops]) for c in range(3)], -1)
    img = sky(y)
    clouds = smooth(0.52, 0.80, fractal(x / 95, y / 17, 700, 4)) * smooth(60, 130, y) * smooth(285, 230, y)
    img = mix(img, mix(flat("FF9CC4"), rgb("FFE0A8"), smooth(150, 260, y)), 0.55 * clouds)
    d = np.hypot(x - 233, y - 214)                                  # the sun
    img += (0.45 * np.exp(-np.clip(d - 92, 0, None) / 38))[..., None] * rgb("FF7A50")
    disc = smooth(93, 91.6, d)
    for k in range(6):                                              # gaps that widen towards the horizon
        at, wide = 226 + k * 13.5, 1.0 + k * 0.75
        disc = disc * (1 - smooth(wide + 0.5, wide - 0.5, np.abs(y - at)))
    img = mix(img, mix(flat("FFF0A0"), rgb("FF4F8E"), smooth(130, 292, y)), disc)

    town = Image.new("L", (N * S, N * S))                           # skyline
    draw, lights, px = ImageDraw.Draw(town), [], -4
    while px < N + 4:
        w, far = r.uniform(11, 25), abs(px - 233) / 233
        h = r.uniform(10, 24) + 48 * far * r.uniform(0.5, 1)
        draw.rectangle([px * S, (sea - h) * S, (px + w) * S, sea * S], fill=255)
        if r.random() < 0.5:
            draw.rectangle([(px + w * 0.3) * S, (sea - h - 6) * S, (px + w * 0.7) * S, sea * S], fill=255)
        for _ in range(int(w * h / 42)):
            lights.append((r.uniform(px + 2, px + w - 2), r.uniform(sea - h + 3, sea - 3), r.choice(["FFE08A", "5CF2E3", "FF6AC8"])))
        px += w + r.uniform(-1, 3)
    img = mix(img, mix(flat("4A1767"), rgb("7A2A78"), smooth(220, sea, y)), np.asarray(town, np.float32) / 255)
    for lx, ly, c in lights:
        img = mix(img, rgb(c), 0.9 * smooth(1.3, 0.5, np.maximum(np.abs(x - lx), np.abs(y - ly))))

    depth = np.clip((y - sea) / (N - sea), 0, 1)                    # ocean
    ripple = fractal(x / (16 + 60 * depth), (y - sea) / (1.6 + 9 * depth), 800, 3) - 0.5
    water = sky(np.clip(sea - (y - sea) * 1.35 + ripple * 90, 0, sea))
    water = mix(water * rgb("C8A0D8"), rgb("1B0D45"), 0.25 + 0.6 * smooth(0, 0.9, depth))
    glitter = smooth(0.10, 0.22, ripple) * np.exp(-((x - 233) / (40 + 60 * depth)) ** 2) * (1 - 0.8 * depth)
    water = mix(water, rgb("FFE2A0"), 0.85 * glitter)
    img = mix(img, water, smooth(sea - 0.4, sea + 0.4, y))

    trees = Image.new("L", (N * S, N * S))
    palm(trees, (62, 400), (112, 176), -34, 66, r)
    palm(trees, (28, 380), (62, 238), -8, 50, r)
    palm(trees, (408, 400), (362, 190), 30, 62, r)
    palm(trees, (440, 380), (411, 252), 6, 46, r)
    trees = np.asarray(trees, np.float32) / 255
    img = mix(img, mix(flat("2A0E4A"), rgb("12062A"), smooth(150, 380, y)), trees)
    img = mix(img, rgb("12062A"), 0.75 * smooth(330, 440, y))       # calm area for the text
    img = mix(img, rgb("0D0420"), 0.8 * band(203, 231, 3))         # track of the rev arc
    return img


def classic():
    """Cream enamel dial of the 1960s: a chrome ring, and a small dial for the engine speed at (233, 334)."""
    grain = fractal(x / 1.6, y / 1.6, 900, 2) - 0.5
    img = mix(flat("FBF3DC"), rgb("D9C49A"), smooth(60, 235, np.hypot(x - 205, y - 190))) * (1 + 0.035 * grain)[..., None]
    age = smooth(0.56, 0.86, fractal(x / 70, y / 70, 910, 4))
    img = mix(img, rgb("C9AE7C"), 0.35 * age)
    img = mix(img, rgb("23180F"), 0.85 * band(214.6, 216.0))
    img = mix(img, rgb("A32A1E"), 0.9 * band(148, 149.6) * smooth(300, 285, y))     # thin red inner line
    # Small dial: a step down, with fine turned grooves
    r = np.hypot(x - 233, y - 334)
    img *= (1 - 0.42 * np.exp(-np.clip(r - 61, 0, None) / 5) * (r > 61))[..., None]
    turned = 0.5 + 0.5 * np.sin(r * 2 * np.pi / 2.2)
    small = mix(flat("EFE0BC"), rgb("CDB585"), smooth(-50, 60, (x - 233) * 0.6 + (y - 334) * 0.8)) * (1 - 0.07 * turned)[..., None]
    small *= (0.72 + 0.28 * smooth(61, 50, r + 0.10 * ((x - 233) + (y - 334))))[..., None]
    img = mix(img, small, smooth(61.4, 60.6, r))
    t = np.arctan2(y - 334, x - 233)
    rim = 0.5 + 0.5 * np.cos(2 * (t + 0.9))
    img = mix(img, mix(flat("4B4E55"), rgb("FFFFFF"), rim ** 2), smooth(0.6, -0.4, np.abs(r - 62) - 2.2))
    # Window for the digits, above the center
    edge = np.hypot(np.maximum(np.abs(x - 233) - 34, 0), np.maximum(np.abs(y - 150) - 10, 0))
    img *= (1 - 0.30 * np.exp(-np.clip(edge - 9, 0, None) / 4) * (edge > 9))[..., None]
    img = mix(img, mix(flat("6A6D74"), rgb("F6F8FF"), smooth(170, 130, y)), smooth(9.6, 8.6, edge))
    img = mix(img, mix(flat("050506"), rgb("2B2A28"), smooth(9, 0, np.abs(y - 150))), smooth(7.0, 6.2, edge))
    img *= (1 - 0.55 * smooth(208, 224, rad) * (0.5 + 0.5 * np.cos(ang + 2.3)))[..., None]  # shadow of the bezel
    a, m = metal(219, 233, "33363D", "FFFFFF")
    img = mix(img, a, m)
    return mix(img, rgb("0B0B0D"), band(225.2, 226.6))


def turbo(turn=0.0):
    """A compressor wheel in its cast housing. turn: degrees; the wheel looks the same after 60."""
    img = mix(flat("1B1F27"), rgb("06070A"), smooth(120, 233, rad))
    img *= (1 + 0.5 * (fractal(x / 2.2, y / 2.2, 940, 3) - 0.5))[..., None]
    outer = 126.0                                                   # housing: a cast, rounded ring
    bulge = np.clip((rad - 94) / (outer - 94), 0, 1)
    slope = np.cos(np.pi * bulge)                                   # 1 at the inner edge, -1 at the outer
    light = np.clip(0.42 - 0.52 * slope * np.cos(ang + 2.2), 0.03, 1)
    cast = 1 + 0.30 * (fractal(x / 1.5, y / 1.5, 950, 3) - 0.5)
    shell = mix(flat("23272E"), rgb("D9DEE6"), light) * cast[..., None]
    img *= (1 - 0.7 * np.exp(-np.clip(rad - outer, 0, None) / 9) * (rad > outer))[..., None]
    img = mix(img, shell, smooth(outer + 0.6, outer - 0.6, rad))
    for k in range(6):                                              # screws
        a = np.radians(60 * k + 20)
        d = np.hypot(x - 233 - 110 * np.cos(a), y - 233 - 110 * np.sin(a))
        img *= (1 - 0.55 * np.exp(-np.clip(d - 6, 0, None) / 2.5) * (d > 6))[..., None]
        img = mix(img, mix(flat("5B616B"), rgb("F4F7FC"), smooth(8, -8, (x - 233 - 110 * np.cos(a)) + (y - 233 - 110 * np.sin(a)))), smooth(6.4, 5.6, d))
        img = mix(img, rgb("0C0E12"), smooth(3.2, 2.6, d))
    img = mix(img, rgb("020203"), smooth(94.6, 93.4, rad))          # the throat
    # Six long blades and six short ones
    q = np.clip(rad / 91, 0.05, 1)
    lean = ang - np.radians(turn) + 0.95 * q ** 1.6
    for count, start, first in ((6, 0.0, 0.20), (6, np.pi / 6, 0.52)):
        p = ((lean - start) * count / (2 * np.pi)) % 1
        wide = 0.36 - 0.10 * q
        inside = smooth(0.0, 0.035, p) * smooth(wide, wide - 0.03, p) * smooth(first - 0.012, first + 0.012, q) * smooth(91.6, 90.4, rad)
        face = 0.24 + 0.62 * np.clip(1 - p / wide, 0, 1) ** 1.5 * (0.55 + 0.45 * np.cos(ang + 2.2)) + 0.12 * np.cos(q * 9)
        edge = np.exp(-(p / 0.028) ** 2) + 0.35 * np.exp(-((q - first) / 0.02) ** 2)
        img = mix(img, mix(flat("161A21"), rgb("DCE6F4"), np.clip(face + 0.8 * edge, 0, 1)), inside)
    hub = 0.5 + 0.5 * np.cos(ang + 2.2)
    img = mix(img, mix(flat("30353E"), rgb("FFFFFF"), hub * smooth(25, 8, rad) + 0.12), smooth(23.6, 22.4, rad))
    nut = np.max([np.abs((x - 233) * np.cos(np.radians(turn) + k * np.pi / 3) + (y - 233) * np.sin(np.radians(turn) + k * np.pi / 3)) for k in range(3)], 0)
    img = mix(img, mix(flat("8A5A14"), rgb("FFE09A"), 0.5 + 0.5 * np.cos(ang + 2.2)), smooth(11.4, 10.6, nut))
    img = mix(img, rgb("3A2608"), smooth(5.4, 4.6, rad))
    color, mask = metal(228, 233, "14171D", "AEB9CC")
    return mix(img, color, mask)


def wheel():
    """The middle 190 x 190 pixels of turbo() in 6 positions, 10 degrees apart, one below the other."""
    a = (N - 190) // 2 * S
    return [turbo(10 * k)[a:a + 190 * S, a:a + 190 * S] for k in range(6)]


def hud():
    """Dusk above the clouds, dark enough for the green lines of a head-up display."""
    img = np.stack([np.interp(y, [0, 150, 270, 330, 466], [rgb(c)[k] for c in ("02040D", "0A1533", "1D2A52", "3B2F52", "0B0D1C")]) for k in range(3)], -1)
    r = np.random.default_rng(12)
    for _ in range(110):
        cx, cy, p = r.uniform(0, N), r.uniform(0, 230), r.uniform(0.2, 0.9)
        j0, j1, i0, i1 = int(max(cy - 4, 0) * S), int((cy + 4) * S), int(max(cx - 4, 0) * S), int((cx + 4) * S)
        img[j0:j1, i0:i1] += (np.exp(-((x[j0:j1, i0:i1] - cx) ** 2 + (y[j0:j1, i0:i1] - cy) ** 2) / 0.6) * p)[..., None]
    for k, (top, far, c0, c1) in enumerate(((290, 60, "4A3A62", "1B1B38"), (330, 95, "33294C", "10122A"), (378, 140, "1B1832", "070817"))):
        h = top + 34 * (fractal(x / far, x * 0 + k * 7, 970 + k, 5) - 0.5) * 2
        puff = fractal(x / (far * 0.45), y / 22, 980 + 5 * k, 5)
        img = mix(img, mix(flat(c0), rgb(c1), np.clip((y - h) / 75 + 0.8 * (0.5 - puff), 0, 1)), smooth(-3, 5, y - h + 16 * (puff - 0.5)))
    img += (0.05 * smooth(26, 0, np.abs((x * 0.8 + y * 0.6) - 250)) + 0.03 * smooth(9, 0, np.abs((x * 0.8 + y * 0.6) - 300)))[..., None] * rgb("BFD8FF")
    img *= (0.80 - 0.42 * smooth(150, 233, rad))[..., None]
    img += (0.035 * np.exp(-(rad / 150) ** 2))[..., None] * rgb("40FFA0")
    color, mask = metal(228, 233, "0C0F14", "7D8896")
    return mix(img, color, mask)


CAR = """
......KKKKKKKKKKKKKK......
.....KBBBBBBBBBBBBBBK.....
....KBCCCCCCCCCCCCCCBK....
...KBCCDDDDDDDDDDDDCCBK...
..KBCCDDDDDDDDDDDDDDCCBK..
.KRRRRRRRRWWRRWWRRRRRRRRK.
KRRRRRRRRRWWRRWWRRRRRRRRRK
KOOOOOOOOOWWOOWWOOOOOOOOOK
KRYPYPYPRRWWRRWWRRPYPYPYRK
KRYPYPYPRRWWRRWWRRPYPYPYRK
KRRRRRRRRRRNNNNRRRRRRRRRRK
KKGGGGGGGGGNNNNGGGGGGGGGKK
KTTTTKKKKKKKKKKKKKKKKTTTTK
KTTTTKSSK........KSSKTTTTK
.TTTT................TTTT.
"""


def pixel():
    """A night drive in big pixels of 4 x 4."""
    n = 117
    r = np.random.default_rng(33)
    img = np.zeros((n, n, 3), np.float32)
    sky = ["0B0826", "140C38", "20104C", "331560", "4E1B72", "74247E", "A23484"]
    for j in range(62):
        v = j / 62 * (len(sky) - 1)
        for i in range(n):                                          # the bands blend in a checkered pattern
            img[j, i] = rgb(sky[min(int(v + (0.30 if (i + j) % 2 else -0.05)), len(sky) - 1)])
    for _ in range(55):
        img[r.integers(2, 40), r.integers(0, n)] = rgb(r.choice(["FFFFFF", "8FA0FF", "FFD0F0"]))
    j, i = np.mgrid[0:n, 0:n]
    moon = (i - 92) ** 2 + (j - 30) ** 2 <= 49
    img[moon] = rgb("FFF2C4")
    img[moon & ((i - 95) ** 2 + (j - 28) ** 2 > 52)] = rgb("E2C58A")
    for low, color, light in ((7, "2A1454", None), (0, "150A30", ("FFD35A", "5CE8FF", "FF6AC8"))):
        px = -2
        while px < n:
            w, h = r.integers(5, 11), r.integers(7, 17) - low // 3 + low
            img[62 - h:62, max(px, 0):max(px + w, 0)] = rgb(color)
            if light:
                for a in range(px + 1, px + w - 1, 2):
                    for b in range(62 - h + 2, 60, 3):
                        if 0 <= a < n and r.random() < 0.55:
                            img[b, a] = rgb(r.choice(light))
            px += w + r.integers(0, 2)
    for a in range(62, n):                                          # grass, curb and road
        t = (a - 62) / (n - 62)
        stripe = int(9 / (t + 0.10)) % 2
        img[a, :] = rgb("0E4A3A" if stripe else "0B3B32")
        half = 4 + 58 * t
        road = np.abs(np.arange(n) - 58) <= half
        curb = np.abs(np.arange(n) - 58) <= half + 1 + 4 * t
        img[a, curb] = rgb("F04A5A" if stripe else "F4F0E8")
        img[a, road] = rgb("2B2A40" if stripe else "302F47")
    colors = dict(K="0A0814", B="7A1024", C="8FD8FF", D="1B2E5A", R="E02440", O="A8142E", W="F6F4FF", P="FF3B3B", Y="FFC24A",
                  N="FFF6C0", G="8A8CA0", T="15131F", S="C9CCDC")
    for a, row in enumerate(CAR.split()):
        for b, c in enumerate(row):
            if c != ".":
                img[80 + a, 45 + b] = rgb(colors[c])
    img[95, 47:69] = rgb("12101C")
    return np.repeat(np.repeat(img, 4 * S, 0), 4 * S, 1)[S:S + N * S, S:S + N * S]


def orbit():
    """The night side of a planet from orbit, with city lights and the first light on its edge."""
    img = mix(flat("01020A"), rgb("070B22"), smooth(0, 300, y))
    cloud = smooth(0.50, 0.85, fractal(x / 120 + y / 260, y / 85, 1000, 6)) * np.exp(-(((x - y * 0.6 - 60) / 150) ** 2))
    img = mix(img, mix(flat("3A1F7A"), rgb("C04A9A"), fractal(x / 60, y / 60, 1010, 3)), 0.42 * cloud)
    r = np.random.default_rng(5)
    for _ in range(330):
        cx, cy = r.uniform(0, N), r.uniform(0, 330)
        size, p = r.choice([0.5, 0.75, 1.3], p=[0.7, 0.25, 0.05]), r.uniform(0.25, 1)
        j0, j1, i0, i1 = int(max(cy - 6, 0) * S), int((cy + 6) * S), int(max(cx - 6, 0) * S), int((cx + 6) * S)
        d2 = (x[j0:j1, i0:i1] - cx) ** 2 + (y[j0:j1, i0:i1] - cy) ** 2
        img[j0:j1, i0:i1] += (p * (np.exp(-d2 / size ** 2) + (0.12 if size > 1 else 0) * np.exp(-d2 / 9)))[..., None] * rgb(r.choice(["FFFFFF", "BFD0FF", "FFE0C0"]))
    # A small planet with rings
    u0, v0 = x - 116, y - 118
    a, b = u0 * np.cos(-0.42) + v0 * np.sin(-0.42), -u0 * np.sin(-0.42) + v0 * np.cos(-0.42)
    d, ring = np.hypot(u0, v0), np.hypot(a, b / 0.27)
    bands = 0.5 + 0.5 * np.sin(b * 0.62 + 1.2 * fractal(a / 14, b / 5, 1020, 3))
    ball = mix(mix(flat("B9793F"), rgb("FFE2B0"), bands), rgb("120A14"), smooth(-14, 24, u0 * 0.75 + v0 * 0.66))
    hoop = smooth(31, 32.5, ring) * smooth(51, 49.5, ring) * (0.55 + 0.45 * np.sin(ring * 1.35)) * (1 - 0.85 * smooth(1.3, 0.7, np.abs(ring - 42.5)))
    hoops = mix(flat("8C7458"), rgb("FFF0D0"), smooth(51, 32, ring))
    img = mix(img, hoops, 0.9 * hoop * (b < 0))
    img = mix(img, ball, smooth(23.6, 22.4, d))
    img = mix(img, hoops, 0.9 * hoop * (b >= 0))
    # The big planet: center far below, with a thin bright line of air
    R = 520.0
    up = np.hypot(x - 262, y - (286 + R)) - R
    sun = np.exp(-((x - 338) / 105) ** 2)
    img += (np.exp(-np.clip(up, 0, None) / 16) * (up > -1) * (0.20 + 0.75 * sun))[..., None] * rgb("3C8CFF")
    img += (np.exp(-np.clip(up, 0, None) / 4) * (up > -1) * (0.30 + 0.9 * sun))[..., None] * rgb("9FD4FF")
    land = fractal(x / 58, y / 34, 1030, 6)
    ground = mix(flat("030816"), rgb("0D1B30"), smooth(0.44, 0.56, land))
    town = smooth(0.70, 0.92, noise(x / 2.1, y / 1.7, 1040)) * smooth(0.50, 0.68, fractal(x / 22, y / 13, 1050, 4)) * smooth(0.46, 0.54, land)
    ground += (1.5 * town)[..., None] * rgb("FFB45A")
    ground = mix(ground, rgb("8FA6CC"), 0.20 * smooth(0.52, 0.80, fractal(x / 75 + 9, y / 16, 1060, 6)))
    ground += (np.exp(np.clip(up, None, 0) / 13) * (0.10 + 0.75 * sun))[..., None] * rgb("3F8EF5")
    ground *= (1 - 0.55 * smooth(330, 370, y))[..., None]           # calm area for the text
    img = mix(img, ground, smooth(0.7, -0.7, up))
    flare = np.hypot(x - 338, (y - 291) * 1.6)
    img += (0.9 * np.exp(-(flare / 11) ** 2) + 0.35 * np.exp(-flare / 26))[..., None] * rgb("FFF4DC")
    img = mix(img, rgb("02030B"), 0.72 * band(200, 230, 2))         # track of the moon
    color, mask = metal(230, 233, "0C1020", "8FA6D8")
    return mix(img, color, mask)


def shanshui():
    """Blue-green landscape on silk, in a lacquer ring with a gold meander. The seal says "a safe journey"."""
    r = np.random.default_rng(18)
    weave = 0.5 * noise(x / 0.9, y / 5, 1200) + 0.5 * noise(x / 5, y / 0.9, 1201) - 0.5
    img = mix(flat("DDBF86"), rgb("F1DDB0"), np.exp(-(((x - 233) / 150) ** 2 + ((y - 150) / 95) ** 2)))
    img = mix(img, rgb("A98450"), 0.30 * smooth(0.50, 0.80, fractal(x / 95, y / 70, 1210, 5)))
    # Sun of cinnabar, behind thin mist
    d = np.hypot(x - 338, y - 104)
    img = mix(img, rgb("C8371F"), 0.88 * smooth(19.6, 18.6, d))

    def ridge(peaks, rough, seed):
        """Height of a chain of steep, rounded peaks."""
        h = np.full(N * S, 420.0, np.float32)
        for cx, top, w in peaks:
            t = np.abs(u - cx - 5 * (noise(u / 9, u * 0 + cx, seed) - 0.5)) / w
            h = np.minimum(h, top + (420 - top) * (1 - np.exp(-1.25 * t ** 1.55)))
        return h + rough * (fractal(u / 17, u * 0 + 3, seed + 1, 5) - 0.5)

    def mountain(img, peaks, rough, seed, blue, green, earth, foot, haze):
        h = ridge(peaks, rough, seed)[None, :]
        depth = y - h
        lean = np.gradient(ridge(peaks, 0, seed)) * S
        folds = fractal((x + 0.55 * depth * np.sign(lean)[None, :]) / 6.5, y / 46, seed + 10, 4)     # strokes that run down the slopes
        stone = mix(mix(flat(blue), rgb(green), smooth(8, 62, depth + 34 * (folds - 0.5))), rgb(earth), smooth(60, 135, depth + 30 * (folds - 0.5)))
        side = np.clip(0.5 + 0.30 * np.tanh(lean[None, :]) , 0, 1)
        stone = stone * (0.66 + 0.44 * side)[..., None] * (0.74 + 0.52 * smooth(0.36, 0.64, folds))[..., None]
        stone = mix(stone, rgb("14313F"), 0.55 * smooth(0.055, 0.0, np.abs(folds - 0.43)) * smooth(130, 20, depth))
        stone = mix(stone, rgb("F0C860"), 0.85 * smooth(2.1, 1.0, np.abs(depth - 3.2)) * smooth(0.40, 0.55, fractal(x / 13, y / 13, seed + 20, 2)))
        stone = mix(stone, rgb("1B2C3A"), smooth(1.4, 0.4, np.abs(depth - 0.4)))
        stone = mix(stone, rgb("EBD6A6"), np.clip(haze + (1 - haze) * smooth(foot - 46, foot, y + 26 * (fractal(x / 60, y / 14, seed + 30, 4) - 0.5)), 0, 1))
        return mix(img, stone, smooth(-0.5, 0.5, depth) * smooth(foot + 12, foot - 10, y))

    img = mountain(img, ((92, 206, 44), (150, 182, 38), (205, 248, 40), (252, 262, 44), (300, 214, 44), (372, 178, 40), (425, 210, 44)), 9, 1300, "7FA6B8", "93B6A4", "D8C090", 296, 0.38)
    img = mountain(img, ((58, 196, 44), (112, 232, 40), (398, 204, 46), (346, 244, 42), (438, 236, 40)), 11, 1340, "2C6E9E", "3E9A84", "B98F55", 336, 0.0)
    img = mountain(img, ((40, 262, 50), (100, 284, 52), (424, 266, 56), (368, 296, 46)), 10, 1380, "1D5A92", "2E8C76", "A87C48", 366, 0.0)
    # River: fine ripples in the open middle
    water = smooth(300, 330, y) * smooth(470, 380, y)
    ripple = np.abs(np.sin(y * 0.62 + 2.2 * noise(x / 26, y / 9, 1400)))
    img = mix(img, rgb("6E97A0"), 0.30 * water * smooth(0.86, 0.98, ripple) * smooth(0.42, 0.62, noise(x / 24, y / 3, 1410)))
    # Pavilion, boat and geese in ink
    ink = Image.new("L", (N * S, N * S))
    pen = ImageDraw.Draw(ink)
    poly = lambda pts: pen.polygon([(px * S, py * S) for px, py in pts], fill=255)
    for level, (py, w) in enumerate(((236, 21), (222, 16), (209, 11))):
        cx = 118
        poly([(cx - w - 3, py - 3.5), (cx - w + 3, py), (cx + w - 3, py), (cx + w + 3, py - 3.5), (cx + w * 0.42, py - 7), (cx - w * 0.42, py - 7)])
        for q in np.linspace(-0.66, 0.66, 4):
            pen.line([(cx + q * w) * S, py * S, (cx + q * w) * S, (py + 8) * S], fill=255, width=int(1.7 * S))
        pen.line([(cx - w * 0.8) * S, (py + 7.6) * S, (cx + w * 0.8) * S, (py + 7.6) * S], fill=255, width=int(1.6 * S))
    pen.line([118 * S, 202 * S, 118 * S, 193 * S], fill=255, width=int(1.8 * S))
    poly([(212, 310), (222, 315.5), (250, 315.5), (263, 308.5), (249, 312), (224, 312)])
    pen.chord([(226 * S), (302 * S), (244 * S), (320 * S)], 180, 360, fill=255)
    poly([(253, 311), (254.5, 301.5), (257, 301.5), (257.5, 311)])
    pen.ellipse([254 * S, 297.4 * S, 257.6 * S, 301 * S], fill=255)
    pen.line([259 * S, 293 * S, 252 * S, 318 * S], fill=255, width=S)
    for k in range(7):
        bx, by, g = 96 + 13.5 * k, 92 + (9 * abs(k - 2) if k > 2 else 6.5 * abs(k - 2)), 1.0
        for side in (-1, 1):
            pen.line([bx * S, by * S, (bx + side * 3) * S, (by - 2.6) * S, (bx + side * 6.4) * S, (by - 1.2) * S], fill=255, width=int(1.5 * S), joint="curve")
    img = mix(img, rgb("2A2018"), 0.92 * np.asarray(ink, np.float32) / 255)
    # Seal: read from the right column to the left. This needs the font Noto Serif CJK.
    seal = Image.new("L", (N * S, N * S))
    pen = ImageDraw.Draw(seal)
    pen.rounded_rectangle([350 * S, 134 * S, 384 * S, 168 * S], 4 * S, fill=255)
    font = ImageFont.truetype("/usr/share/fonts/noto-cjk/NotoSerifCJK-Black.ttc", int(15.5 * S), index=2)
    for word, px, py in (("\u4e00", 375, 143), ("\u8def", 375, 159), ("\u5e73", 359, 143), ("\u5b89", 359, 159)):
        pen.text((px * S, py * S), word, fill=0, font=font, anchor="mm")
    img = mix(img, rgb("B3261B"), 0.93 * np.asarray(seal, np.float32) / 255 * smooth(0.16, 0.30, fractal(x / 2.4, y / 2.4, 1420, 2)))
    img *= (1 + 0.11 * weave)[..., None]
    # Lacquer ring with a meander
    pattern = np.array([[int(c) for c in row] for row in ("11111111", "10000000", "10111110", "10100010", "10101110", "10100000", "10111111")], np.float32)
    cells = 60
    a = (ang / (2 * np.pi) * cells) % 1 * 8
    b = (229 - rad) / 23 * 7
    gold = pattern[np.clip(b.astype(int), 0, 6), np.clip(a.astype(int), 0, 7)]
    lacquer = mix(flat("4A0D0C"), rgb("7C1A14"), 0.5 + 0.5 * np.cos(ang + 2.2))
    ring = mix(lacquer, rgb("A8742E"), 0.62 * gold)
    img *= (1 - 0.5 * np.exp(-np.clip(203 - rad, 0, None) / 6) * (rad < 203))[..., None]
    img = mix(img, ring, band(204, 233))
    for r0, r1 in ((202, 205), (229, 233)):
        color, mask = metal(r0, r1, "6E4A16", "FFE6A0")
        img = mix(img, color, mask)
    return img


def chrome():
    """A ring of polished metal that mirrors a bright sky, a dark horizon and the ground. Gray: face_chrome.c gives it its color."""
    r0, r1 = 181.0, 231.0
    t = np.clip((rad - (r0 + r1) / 2) / ((r1 - r0) / 2), -1, 1)     # across the ring, -1 to 1: a round bar
    out, up = t, np.sqrt(1 - t * t)                                 # its surface looks outward and toward the driver
    nx, ny = out * np.cos(ang), out * np.sin(ang)
    height = 2 * up * -ny                                           # where the eye's ray goes after the mirror: up is positive
    side = 2 * up * nx
    wave = 0.16 * np.sin(side * 5 + 1.0) + 0.07 * np.sin(side * 11 + ang * 3)
    h = height + wave
    sky = 0.42 + 0.50 * smooth(0.05, 0.95, h)
    ground = 0.10 + 0.34 * smooth(-0.1, -1.0, h)
    v = np.where(h > 0, sky, ground)
    v = v * (1 - 0.88 * np.exp(-((h + 0.02) / 0.10) ** 2))          # the horizon
    v += 0.75 * np.exp(-((h - 0.62) / 0.13) ** 2) * smooth(-0.9, 0.7, -side)    # a window
    v += 0.40 * np.exp(-((h + 0.55) / 0.08) ** 2) * smooth(-0.6, 0.8, side)     # and its light on the ground
    v *= 0.35 + 0.65 * up ** 0.5                                    # darker where the surface turns away
    mask = smooth(r0 - 0.6, r0 + 0.6, rad) * smooth(r1 + 0.6, r1 - 0.6, rad)
    glow = 0.16 * np.exp(-np.clip(r0 - rad, 0, None) / 10) * (rad < r0) * (0.6 - 0.4 * np.sin(ang))   # light on the glass inside
    return np.repeat((np.clip(v, 0, 1) * mask + glow * (1 - mask))[..., None], 3, -1)


def porcelain():
    """A glazed white dial: a soft shadow under the disc in the middle, and a raised edge."""
    light = -(np.cos(ang + 2.2))                                    # 1 at the lower right, away from the light
    img = mix(flat("FDFDFB"), rgb("E6E7E6"), smooth(-190, 260, (x - 233) * 0.6 + (y - 233) * 0.8))
    img = mix(img, rgb("FFFFFF"), 0.8 * np.exp(-(np.hypot(x - 150, y - 118) / 88) ** 2))              # the glaze
    shadow = np.hypot(x - 236, y - 240) - 98
    img *= (1 - 0.30 * np.exp(-np.clip(shadow, 0, None) / 9) * (rad > 97))[..., None]
    img *= (1 - 0.16 * np.exp(-((rad - 229) / 3.5) ** 2) * (0.5 - 0.5 * light))[..., None]
    img = mix(img, rgb("C9CBCC"), 0.9 * smooth(229.5, 233, rad) * (0.45 + 0.55 * light.clip(0, 1)))
    return img


def star():
    """A five-pointed star, as a 30 x 30 mask."""
    big = Image.new("L", (240, 240))
    points = [(120 + q * np.sin(k * np.pi / 5), 126 - q * np.cos(k * np.pi / 5)) for k in range(10) for q in [112 if k % 2 == 0 else 50]]
    ImageDraw.Draw(big).polygon(points, fill=255)
    out = Path(__file__).resolve().parent.parent / "main/assets/star.a8"
    out.write_bytes(big.resize((30, 30), Image.LANCZOS).tobytes())


def save(name, img, png):
    if isinstance(img, list):                                       # small pictures, one below the other
        img = np.concatenate(img)
    h, w = img.shape[0] // S, img.shape[1] // S
    img = np.clip(img, 0, 1).reshape(h, S, w, S, 3).mean((1, 3))
    # Ordered dither, so that the gradients do not band in 16-bit color
    bayer = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16
    d = np.tile(bayer, (h // 4 + 1, w // 4 + 1))[:h, :w]
    r5, g6, b5 = (np.floor(np.clip(img[..., c] * m + d, 0, m)).astype(np.uint16) for c, m in ((0, 31), (1, 63), (2, 31)))
    out = Path(__file__).resolve().parent.parent / f"main/assets/{name}.rgb565"
    out.write_bytes((r5 << 11 | g6 << 5 | b5).astype("<u2").tobytes())
    if png:
        Image.fromarray((img * 255).astype(np.uint8)).save(Path(png) / f"{name}.png")


pictures = {f.__name__: f for f in (moonrise, carbon, comic, car, instrument, city, watch, vice,
                                    classic, turbo, wheel, hud, pixel, orbit, shanshui, chrome, porcelain)}
if __name__ == "__main__":                                          # not for make_car.py
    args = sys.argv[1:]
    png = args.pop(args.index("--png") + 1) if "--png" in args else None
    for name in [a for a in args if a != "--png"] or pictures:
        save(name, pictures[name](), png)
    star()
