// Neon sunset: a rev arc from pink to teal, and five stars that fill up with the revs.
#include <stdlib.h>
#include "face.h"

#define MARKS 60
#define RPM_MAX 8000
#define STARS 5
#define PINK 0xFF4FB0
#define TEAL 0x3FF0E0
#define DEEP HEX(0x1A0838)

static lv_obj_t *arc, *speed, *shadow, *unit, *gear, *boost, *boost_unit, *coolant, *stars[STARS];
static int lit;

static void draw(lv_layer_t *layer)
{
    for (int i = 0; i < MARKS; i++) {
        lv_color_t c = i < 45 ? lv_color_mix(HEX(PINK), HEX(TEAL), i * 255 / 45) : HEX(0xFFC24F);
        ui_radial(layer, 135 + (i + 0.5f) * 270 / MARKS, 208, 226, 8, i < lit ? c : HEX(0x3A1B5E));
    }
}

static lv_obj_t *reading(lv_obj_t *scr, int cx, uint32_t color, const char *name, lv_obj_t **label)
{
    lv_obj_t *l = ui_text(scr, cx, 398, 110, &inter_17, HEX(color), name);
    if (label) *label = l;
    return ui_text(scr, cx, 368, 110, &race_32, lv_color_white(), "");
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_vice);
    arc = ui_canvas(scr, draw);
    for (int i = 0; i < STARS; i++) {
        stars[i] = lv_image_create(scr);
        lv_image_set_src(stars[i], &art_star);
        lv_obj_set_pos(stars[i], MID - 15 + (i - 2) * 38, 62 + abs(i - 2) * 4);
        lv_obj_set_style_image_recolor_opa(stars[i], LV_OPA_COVER, 0);
    }
    shadow = ui_text(scr, MID + 4, 176 + 4, 300, &race_104, DEEP, "");
    speed = ui_text(scr, MID, 176, 300, &race_104, lv_color_white(), "");
    unit = ui_text(scr, MID, 240, 120, &race_20, DEEP, "");
    gear = ui_text(scr, MID, 322, 120, &race_32, HEX(0xFFC24F), "");
    boost = reading(scr, 158, PINK, "", &boost_unit);
    coolant = reading(scr, 308, TEAL, "COOLANT", NULL);
}

static void update(const gauge_data_t *d)
{
    const float rpm = d->v[CH_RPM];
    int marks = isnan(rpm) ? 0 : (int)(rpm * MARKS / RPM_MAX + 0.5f);
    if (marks != lit) ui_ring_changed(arc, 135 + lit * 270.0f / MARKS, 135 + marks * 270.0f / MARKS, 208, 226), lit = marks;
    for (int i = 0; i < STARS; i++) { // the last star lights at the red line, then all blink red
        bool on = rpm >= RPM_RED - (STARS - 1 - i) * 900, blink = rpm >= RPM_RED && lv_tick_get() / 150 % 2;
        ui_set_color(stars[i], 0, LV_STYLE_IMAGE_RECOLOR, blink ? HEX(0xFF3B5C) : on ? HEX(0xFFF3C0) : HEX(0x4A1E6E));
    }
    ui_set_channel(shadow, d, CH_SPEED);
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(unit, ui_us() ? "MPH" : "KM/H");
    char g[8] = "";
    if (!isnan(d->v[CH_GEAR])) snprintf(g, sizeof g, "D%.0f", d->v[CH_GEAR]);
    ui_set_text(gear, g);
    ui_set_channel(boost, d, CH_BOOST);
    ui_set_text(boost_unit, ui_us() ? "BOOST psi" : "BOOST kPa");
    ui_set_number(coolant, ui_value(d, CH_COOLANT), ui_us() ? "%.0f°F" : "%.0f°C");
}

const face_t face_vice = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_GEAR) | BIT_OF(CH_BOOST) | BIT_OF(CH_COOLANT),
    false, create, update, {ART_vice}};
