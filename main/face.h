#pragma once
// Shared by the faces: the face table entry and small LVGL helpers.
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include "art.h"
#include "gauge.h"
#include "lvgl.h"

LV_FONT_DECLARE(inter_136)
LV_FONT_DECLARE(inter_84)
LV_FONT_DECLARE(inter_34)
LV_FONT_DECLARE(inter_24)
LV_FONT_DECLARE(inter_17)
LV_FONT_DECLARE(race_104)
LV_FONT_DECLARE(race_32)
LV_FONT_DECLARE(race_20)
LV_FONT_DECLARE(comic_96)
LV_FONT_DECLARE(comic_54)
LV_FONT_DECLARE(comic_22)
LV_FONT_DECLARE(pixel_16)
LV_FONT_DECLARE(pixel_64)


#define SIZE 466
#define MID 233
#define FUEL_LOW 12    // %: the number turns red, and the gauge offers a gas station
#define RPM_RED 6000
#define COOLANT_HOT 115 // deg C
#define TIRE_LOW 190 // kPa
#define HEX(c) lv_color_hex(c)

typedef struct {
    uint32_t channels;
    bool own_status;    // the face shows the link state itself, or does not need it
    void (*create)(lv_obj_t *scr);
    void (*update)(const gauge_data_t *d);
    art_t art[2];       // the pictures it needs
} face_t;

extern const face_t face_sunset, face_race, face_comic_tach, face_comic_grid, face_comic_tires,
    face_g, face_overview, face_clock, face_map, face_vice, face_classic, face_turbo, face_hud, face_pixel, face_orbit, face_shanshui, face_sprint, face_liquid, face_chrome, face_dial;

void ui_picture(lv_obj_t *scr, art_t picture); // full-screen background
lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color);
// A label centered on (cx, cy), in a box of fixed width w.
lv_obj_t *ui_text(lv_obj_t *parent, int cx, int cy, int w, const lv_font_t *font, lv_color_t color, const char *s);
// A transparent full-screen layer with its own draw function.
lv_obj_t *ui_canvas(lv_obj_t *scr, void (*draw)(lv_layer_t *layer));
// An object as large as the screen that sets its pixels itself. pixels: where x = 0, y = 0 would be; right and bottom are after the last.
typedef void (*paint_t)(uint16_t *pixels, int stride, int left, int right, int top, int bottom);
lv_obj_t *ui_pixels(lv_obj_t *scr, paint_t paint);
void ui_pixels_changed(lv_obj_t *o, paint_t paint); // all of them. For a screen with nothing else on it: LVGL draws only if it has to
lv_obj_t *ui_ring(lv_obj_t *scr, int diameter, int width, lv_color_t color);

// The channel in the chosen units, and the name of that unit.
float ui_value(const gauge_data_t *d, channel_t ch);
const char *ui_unit(channel_t ch);
bool ui_us(void);
int ui_limit(int kmh);                // the speed limit in the chosen units, as on its sign
int ui_over(const gauge_data_t *d);    // how much too fast the car is, in the chosen units; 0: it is not, or the limit is not known

void ui_set_text(lv_obj_t *label, const char *s);
// LVGL draws an object again even if the color stays the same; this does not.
void ui_color_fuel(lv_obj_t *number, const gauge_data_t *d, lv_color_t usual); // red when it is low
void ui_set_color(lv_obj_t *obj, lv_style_selector_t part, lv_style_prop_t which, lv_color_t color);
void ui_set_number(lv_obj_t *label, float v, const char *format); // NAN shows as "--"
// The channel in the chosen units; US pressures get one decimal.
void ui_set_channel(lv_obj_t *label, const gauge_data_t *d, channel_t ch);

// notes.c
void notes_create(void);
void notes_update(const gauge_data_t *d);

// settings.c
void settings_create(void);
lv_obj_t *settings_screen(page_t page);
void settings_opened(page_t page);
void settings_update(const gauge_data_t *d);
void settings_prompt_create(void);
bool settings_prompt(void); // asks the driver about a new phone, over all faces. True: the question has just come

// Angles in degrees, clockwise, 0 at 3 o'clock, about the screen center.
void ui_radial(lv_layer_t *layer, float angle, int r0, int r1, int width, lv_color_t color);
void ui_line(lv_layer_t *layer, float x0, float y0, float x1, float y1, int width, lv_color_t color);
// The part of a ring between two angles needs a new picture.
void ui_ring_changed(lv_obj_t *layer, float from, float to, int r0, int r1);
void ui_point(float angle, int r, int *x, int *y);

// A pointer with a center, for example of a small dial. It moves softly.
typedef struct {
    lv_obj_t *layer;
    int cx, cy, tail, tip, width;
    lv_color_t color;
    float angle;
} needle_t;
void ui_needle(lv_obj_t *scr, needle_t *needle);
void ui_needle_to(needle_t *needle, float angle);
float ui_ease(float from, float to); // the next step from one value to another; NAN counts as 0
