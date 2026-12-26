#pragma once
#include "lvgl.h"

// Turn the picture in quarter turns. The buffer holds one draw strip.
void rotate_init(lv_display_t *display, void *strip);
void rotate_set(int quarters_clockwise);
// Turn a strip of packed 16-bit pixels just before it goes to the panel.
// Changes the area and returns the pixels to send.
const uint8_t *rotate_strip(lv_area_t *area, const uint8_t *pixels);
