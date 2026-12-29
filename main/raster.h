#pragma once
#include <stdint.h>

// Smooth lines and areas on a round RGB565 picture of MAP_SIZE x MAP_SIZE.
// A raster draws some rows of the picture, so that two tasks can share the work.
typedef struct { float x, y; } point_t;
typedef struct raster raster_t;
raster_t *raster_new(void);
raster_t *raster_new_wide(void); // for a square picture of MAP_WIDE x MAP_WIDE
void raster_begin(raster_t *r, uint16_t *pixels, int top, int bottom, uint16_t background); // at most RASTER_ROWS
// A part of the picture: the columns left to right. Pixel 0, 0 would be at pixels, and a row is stride pixels long.
// Black beside the glass. Then raster_ground() or raster_turn().
void raster_over(raster_t *r, uint16_t *pixels, int stride, int left, int right, int top, int bottom);
void raster_ground(raster_t *r, uint16_t color);
// A picture of the size of the glass above it all, for example of LVGL. Alpha is in the high byte.
typedef struct layer {
    const uint32_t *pixels;
    uint16_t *colors;                      // the same, for the parts that hide what is below
    int16_t from[466], to[466];            // what is not empty in each row
    struct { int16_t from, to; } solid[466][2]; // in there: long parts that hide what is below
} layer_t;
void raster_layer_rows(layer_t *layer, int top, int bottom); // after a change of the pixels
void raster_layer(raster_t *r, const layer_t *layer);

void raster_flat(const uint16_t *wide, uint16_t *flat); // finds where a wide picture has one color, for blocks of 8 x 8 pixels
// Fills the rows from a wide picture: the pixel x, y is at u + x * along - y * down, v + x * down + y * along in it
// flat: from raster_flat(). over: what comes on top later, or NULL
void raster_turn(raster_t *r, const uint16_t *wide, const uint16_t *flat, const layer_t *over, float u, float v, float along, float down);
void raster_line(raster_t *r, point_t a, point_t b, float width, uint16_t color); // round ends
void raster_area_point(raster_t *r, point_t p, int first);                        // first: a new ring starts
void raster_area_fill(raster_t *r, uint16_t color);                               // then forgets the rings; holes turn the other way
void raster_reach(int top, int bottom, int *left, int *right);                    // what the glass shows of these rows

// A sign of size x size alpha values with its middle at p
void raster_sign(raster_t *r, point_t p, const uint8_t *alpha, int size, uint16_t color);

// A picture of width x height pixels with its middle at x, y
void raster_picture(raster_t *r, int x, int y, const uint16_t *colors, const uint8_t *alpha, int width, int height);

#define RASTER_ROWS 64
