#pragma once
// The big pictures. They are in the "art" partition of the flash, in this order, without compression.
// tools/pack_art.py joins them. The program itself is copied to the external memory, so they would fill it;
// only the pictures of the screens in use are in memory.
#include "lvgl.h"

//        name       width height
#define ART_PICTURES(X)    \
    X(moonrise,  466, 466) \
    X(carbon,    466, 466) \
    X(comic,     466, 466) \
    X(car,       466, 466) \
    X(instrument, 466, 466) \
    X(city,      466, 466) \
    X(watch,     466, 466) \
    X(vice,      466, 466) \
    X(classic,   466, 466) \
    X(turbo,     466, 466) \
    X(wheel,     190, 1140) \
    X(hud,       466, 466) \
    X(pixel,     466, 466) \
    X(orbit,     466, 466) \
    X(shanshui,  466, 466) \
    X(chrome,    466, 466) \
    X(porcelain, 466, 466)

typedef enum {
    ART_NONE,
#define X(name, w, h) ART_##name,
    ART_PICTURES(X)
#undef X
    ART_END
} art_t;

#define ART_SLOTS 3                 // a change of the face needs three at most: two for the turbo face, and one for the next
#define ART_BYTES (466 * 466 * 2) // the place that each picture takes

const lv_image_dsc_t *art(art_t picture); // the source for an image; its pixels may come later
void art_load(art_t picture);             // before the screen shows. The last ART_SLOTS pictures stay in memory
LV_IMAGE_DECLARE(art_star);
