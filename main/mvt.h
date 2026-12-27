#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Turns a Mapbox vector tile (zoom 14, 4096 units, OpenMapTiles layers) into the form that map.c
// draws. TileEncoder.java of the phone app does the same.
//
// The tile: x, y (u16 little endian), then features sorted by kind: kind (u8), parts (varint), and
// for each part the point count (varint) and the points (zigzag varint steps from 0, 0).
// A place (a marker of blips.h) has one part with one point.
// The names, after it: for each named road the length and the text, then parts and points as above.
#define MVT_MAX_TILE (48 * 1024)
#define MVT_MAX_NAMES (32 * 1024)

// joined: the data are several tiles in a row that may share features. Returns NULL if damaged.
uint8_t *mvt_convert(const uint8_t *data, size_t size, int x, int y, bool joined, size_t *tile, size_t *names);
