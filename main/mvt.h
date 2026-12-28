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

// joined: the layers are of several tiles that may share features. After a false, or a NULL, there was no memory or the data are damaged.
typedef struct mvt mvt_t;
mvt_t *mvt_new(bool joined);
bool mvt_layer(mvt_t *m, const uint8_t *data, size_t size); // one layer of a tile; the data are not needed later
uint8_t *mvt_finish(mvt_t *m, int x, int y, size_t *tile, size_t *names);
void mvt_free(mvt_t *m);
