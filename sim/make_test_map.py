#!/usr/bin/env python3
"""Write small PMTiles files into a folder for the SD card test in sim.c."""
import gzip, struct, sys
from pathlib import Path


def varint(v):
    out = bytearray()
    while v > 127:
        out.append(v & 127 | 128)
        v >>= 7
    return bytes(out + bytes([v]))


def field(number, data):
    return varint(number << 3 | 2) + varint(len(data)) + data if isinstance(data, bytes) else varint(number << 3) + varint(data)


def zigzag(v):
    return varint(v << 1 if v >= 0 else -v * 2 - 1)


def road(y, name):
    """A road through the whole tile, with its name."""
    shape = varint(9) + zigzag(0) + zigzag(y) + varint(10) + zigzag(4096) + zigzag(0)
    feature = field(2, varint(0) + varint(0)) + field(3, 2) + field(4, shape)
    layer = lambda title, key, value: field(3, field(1, title) + field(2, feature) + field(3, key) + field(4, field(1, value)) + field(15, 2))
    return layer(b"transportation", b"class", b"primary") + layer(b"transportation_name", b"name", name.encode())


def place(x, y, kind, name=None, subclass=None):
    tags = b"".join(varint(i) * 2 for i, v in enumerate((kind, name, subclass)) if v)
    feature = field(2, tags) + field(3, 1) + field(4, varint(9) + zigzag(x) + zigzag(y))
    keys = b"".join(field(3, k) for k in (b"class", b"name", b"subclass"))
    values = b"".join(field(4, field(1, v or b"")) for v in (kind, name, subclass))
    return field(3, field(1, b"poi") + field(2, feature) + keys + values + field(15, 2))


def tile_id(x, y, zoom=14):
    d, s = 0, 1 << zoom - 1
    while s:
        rx, ry = int(x & s > 0), int(y & s > 0)
        d += s * s * (3 * rx ^ ry)
        if not ry:
            if rx:
                x, y = 2 ** zoom - 1 - x, 2 ** zoom - 1 - y
            x, y = y, x
        s //= 2
    return (4 ** zoom - 1) // 3 + d


def table(entries, pack):
    """entries: (id, run, size, offset)"""
    out, last = varint(len(entries)), 0
    for e in entries:
        out += varint(e[0] - last)
        last = e[0]
    for column in (1, 2):
        out += b"".join(varint(e[column]) for e in entries)
    follows = None
    for e in entries:
        out += varint(0 if e[3] == follows else e[3] + 1)
        follows = e[3] + e[2]
    return gzip.compress(out) if pack else out


def write(path, tiles, pack, leaf):
    data, entries = b"", []
    for i, t in sorted((tile_id(*xy), t) for xy, t in tiles.items()):
        entries.append((i, 1, len(t), len(data)))
        data += t
    root, leaves = table(entries, pack), b""
    if leaf:
        leaves = root
        root = table([(entries[0][0], 0, len(leaves), 0)], pack)
    west, east = min(x for x, _ in tiles), max(x for x, _ in tiles)
    import math
    lon = lambda x: int((x / 16384 * 360 - 180) * 1e7)
    lat = lambda y: int(math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / 16384)))) * 1e7)
    at = 127 + len(root)
    head = b"PMTiles\3" + struct.pack("<11Q", 127, len(root), at, 0, at, len(leaves), at + len(leaves), len(data), len(tiles), len(tiles), len(tiles))
    head += struct.pack("<6B4iB2i", 1, 2 if pack else 1, 2 if pack else 1, 1, 14, 14, lon(west + 0.1), lat(6600.9), lon(east + 0.9), lat(6600.1), 14, 0, 0)
    path.write_bytes(head + root + leaves + data)


folder = Path(sys.argv[1])
folder.mkdir(exist_ok=True)
main, cafe = road(2048, "Main Street"), road(1024, "Café Road")
# A bank, a cafe that it hides, a place without a marker, and a bank that belongs to the next tile
main += place(2048, 1900, b"bank") + place(2060, 1900, b"cafe") + place(2300, 1900, b"bollard") + place(4100, 1900, b"bank")
main += place(2200, 1900, b"fuel", b"Tesla Supercharger", b"charging_station") + place(1900, 1900, b"fuel", None, b"charging_station")
write(folder / "west.pmtiles", {(4099, 6600): gzip.compress(main), (4100, 6600): gzip.compress(main)}, True, True)
write(folder / "east.pmtiles", {(4100, 6600): main + cafe, (4101, 6600): b"\x1a\xff\xff\x01broken"}, False, False)
(folder / "damaged.pmtiles").write_bytes(b"PMTiles\3" + bytes(range(119)) + b"x" * 500)
(folder / "notes.txt").write_text("not a map")
