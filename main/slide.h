#pragma once
#include <stdbool.h>
#include "lvgl.h"

// Slides from one screen to the next. Each is drawn once into a picture, and the rows of
// the two pictures go to the panel without LVGL, in step with it (display_frame()).
lv_obj_t *slide_create(void); // returns the screen that shows the slide
void slide_begin(lv_obj_t *from, lv_obj_t *to, bool left); // left: the next one comes from the right
void slide_to(int x);                                      // how far the finger has moved
void slide_end(bool finish);                               // move on, or go back
void slide_stop(void);                                     // now, without the rest of the way
bool slide_active(void);
