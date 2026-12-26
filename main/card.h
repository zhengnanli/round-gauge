#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Maps on the SD card: all *.pmtiles files in its top folder. They hold vector tiles at zoom 14
// with the OpenMapTiles layers, plain or gzip (https://docs.protomaps.com/pmtiles/).
// tools/make_map.sh makes them. A tile that several files have, at a border, is joined.
bool card_mount(void);              // on the board only (card_mount.c)
int card_open(const char *folder);  // reads the tables of contents; returns the number of maps
void card_close(void);
bool card_has(int x, int y);        // any task may ask
// Returns the tile in the form of the gauge (mvt.h), and after it the names, or NULL. The caller frees it.
uint8_t *card_read(int x, int y, size_t *tile, size_t *names);
