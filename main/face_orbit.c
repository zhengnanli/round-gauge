// A planet from orbit. A moon goes around the edge with the engine speed.
#include "face.h"

#define START 135.0f
#define SWEEP 270.0f
#define R 215
#define PARTS 90

static lv_obj_t *track, *moon, *speed, *unit, *values[3], *names[3];
static float at; // rpm
static int lit;

static void draw(lv_layer_t *layer)
{
    for (int i = 0; i <= 8; i++) ui_radial(layer, START + SWEEP * i / 8, R - 7, R + 7, 2, i >= 6 ? HEX(0xFF5A5A) : HEX(0x4A6296));
    for (int i = 0; i < lit; i++) { // short lines make the arc, brighter with the engine speed
        const float a = START + SWEEP * i / PARTS, b = START + SWEEP * (i + 1.3f) / PARTS, k = (float)M_PI / 180;
        ui_line(layer, MID + R * cosf(a * k), MID + R * sinf(a * k), MID + R * cosf(b * k), MID + R * sinf(b * k), 6,
                i >= PARTS * RPM_RED / 8000 ? HEX(0xFF6A5A) : lv_color_mix(HEX(0x9FD8FF), HEX(0x12275A), 255 * i / PARTS));
    }
}

static void create(lv_obj_t *scr)
{
    static const char *const names_[] = {"BOOST", "COOLANT", "FUEL"};
    ui_picture(scr, ART_orbit);
    track = ui_canvas(scr, draw);
    moon = ui_box(scr, 0, 0, 24, 24, 12, HEX(0xF4F1E6));
    lv_obj_set_style_shadow_width(moon, 18, 0);
    lv_obj_set_style_shadow_color(moon, HEX(0x8FD0FF), 0);
    ui_box(moon, 6, 5, 6, 6, 3, HEX(0xCBC6B4));
    ui_box(moon, 13, 12, 5, 5, 3, HEX(0xCBC6B4));
    speed = ui_text(scr, MID + 14, 190, 220, &inter_84, lv_color_white(), "");
    unit = ui_text(scr, MID + 14, 244, 100, &inter_17, HEX(0x9FD4FF), "");
    for (int i = 0; i < 3; i++) {
        const int x = MID + (i - 1) * 104;
        values[i] = ui_text(scr, x, 366, 96, &inter_34, lv_color_white(), "");
        names[i] = ui_text(scr, x, 394, 96, &inter_17, HEX(0x9FD4FF), names_[i]);
    }
}

static void update(const gauge_data_t *d)
{
    const float before = at;
    at = ui_ease(at / 50, d->v[CH_RPM] / 50) * 50;
    at = LV_CLAMP(0, at, 8000);
    if (at != before || !lv_obj_get_x(moon)) {
        int x, y;
        ui_point(START + SWEEP * at / 8000, R, &x, &y);
        lv_obj_set_pos(moon, x - 12, y - 12);
        const int n = at * PARTS / 8000;
        if (n != lit) ui_ring_changed(track, START + SWEEP * lit / PARTS, START + SWEEP * (n + 0.3f) / PARTS, R, R), lit = n;
    }
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(unit, ui_unit(CH_SPEED));
    ui_set_channel(values[0], d, CH_BOOST);
    ui_set_number(values[1], ui_value(d, CH_COOLANT), "%.0f°");
    ui_set_number(values[2], d->v[CH_FUEL], "%.0f");
    ui_color_fuel(values[2], d, lv_color_white());
    ui_set_text(names[0], ui_us() ? "BOOST psi" : "BOOST kPa");
    ui_set_text(names[2], "FUEL %");
}

const face_t face_orbit = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_BOOST) | BIT_OF(CH_COOLANT) | BIT_OF(CH_FUEL), false, create, update, {ART_orbit}};
