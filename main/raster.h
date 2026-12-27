#pragma once
#include <stdint.h>

// Smooth lines and areas on a round RGB565 picture of MAP_SIZE x MAP_SIZE.
// A raster draws some rows of the picture, so that two tasks can share the work.
typedef struct { float x, y; } point_t;
typedef struct raster raster_t;
raster_t *raster_new(void);
void raster_begin(raster_t *r, uint16_t *pixels, int top, int bottom, uint16_t background); // at most RASTER_ROWS
void raster_line(raster_t *r, point_t a, point_t b, float width, uint16_t color); // round ends
void raster_area_point(raster_t *r, point_t p, int first);                        // first: a new ring starts
void raster_area_fill(raster_t *r, uint16_t color);                               // then forgets the rings; holes turn the other way
void raster_ring(raster_t *r, float outer, float inner, float part, uint16_t color, uint16_t track); // part of the turn, from the top
void raster_reach(int top, int bottom, int *left, int *right);                    // what the glass shows of these rows

// A sign of size x size alpha values with its middle at p
void raster_sign(raster_t *r, point_t p, const uint8_t *alpha, int size, uint16_t color);

#define RASTER_ROWS 64
