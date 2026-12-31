// Racing face: segmented engine-speed dial over a large speed, with shift lights.
#include "face.h"

#define START 160.0f // dial angle at 0 rpm
#define SWEEP 220.0f
#define RPM_MAX 8000
#define SEGMENTS 64
#define SHIFT_FIRST 4500 // rpm of the first shift light; one more each 400 rpm
#define LIGHTS 5

static lv_obj_t *dial, *speed, *rpm, *gear, *fuel, *water, *unit, *lights[LIGHTS];
static int lit;

static lv_color_t zone(float r)
{
    return r >= RPM_RED ? HEX(0xFF2A2A) : r >= 3000 ? HEX(0xFFE23A) : HEX(0xDCEBFF);
}

static void draw(lv_layer_t *layer)
{
    for (int i = 0; i <= 32; i++)
        ui_radial(layer, START + SWEEP * i / 32, i % 4 ? 216 : 207, 226, i % 4 ? 2 : 4, zone(i * 250));
    for (int i = 0; i < SEGMENTS; i++)
        ui_radial(layer, START + SWEEP * (i + 0.5f) / SEGMENTS, 182, 199, 6,
                  i < lit ? zone((i + 0.5f) * RPM_MAX / SEGMENTS) : HEX(0x1B1F28));
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_carbon);
    dial = ui_canvas(scr, draw);
    for (int i = 0; i <= 8; i++) {
        int x, y;
        char s[4];
        ui_point(START + SWEEP * i / 8, 166, &x, &y);
        snprintf(s, sizeof s, "%d", i);
        ui_text(scr, x, y, 30, &race_20, zone(i * 1000), s);
    }
    for (int i = 0; i < LIGHTS; i++)
        lights[i] = ui_box(scr, MID - 58 + i * 26, 106, 12, 12, 6, HEX(0x262A33));
    rpm = ui_text(scr, MID, 140, 160, &race_20, lv_color_white(), "");
    speed = ui_text(scr, MID - 4, 204, 270, &race_104, lv_color_white(), "--");
    unit = ui_text(scr, MID, 262, 100, &race_20, HEX(0x8FB4FF), "");
    gear = ui_text(scr, MID, 292, 100, &race_32, HEX(0x8FB4FF), "");
    ui_text(scr, MID, 336, 240, &race_32, HEX(0xFF4040), "MUSTANG");
    ui_text(scr, 152, 372, 90, &race_20, HEX(0xFFB45A), "FUEL");
    ui_text(scr, 314, 372, 90, &race_20, HEX(0x86CCFF), "WATER");
    fuel = ui_text(scr, 162, 398, 90, &race_20, HEX(0xFFB45A), "--");
    water = ui_text(scr, 304, 398, 90, &race_20, HEX(0x86CCFF), "--");
}

static void update(const gauge_data_t *d)
{
    const float *v = d->v;
    float r = isnan(v[CH_RPM]) ? 0 : v[CH_RPM];
    int n = (int)(r * SEGMENTS / RPM_MAX + 0.5f);
    if (n != lit) {
        ui_ring_changed(dial, START + SWEEP * lit / SEGMENTS, START + SWEEP * n / SEGMENTS, 182, 199);
        lit = n;
    }
    for (int i = 0; i < LIGHTS; i++)
        ui_set_color(lights[i], 0, LV_STYLE_BG_COLOR, r < SHIFT_FIRST + i * 400 ? HEX(0x262A33)
                                  : i < 2 ? HEX(0x46D36B) : i < 4 ? HEX(0xFFE23A) : HEX(0xFF2A2A));
    ui_set_number(rpm, v[CH_RPM], "%.0f RPM");
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(unit, ui_us() ? "MPH" : "KM/H");
    if (v[CH_GEAR] > 0) ui_set_number(gear, v[CH_GEAR], "D%.0f");
    else ui_set_text(gear, "");
    ui_set_number(fuel, v[CH_FUEL], "%.0f%%");
    ui_color_fuel(fuel, d, HEX(0xFFB45A));
    ui_set_number(water, ui_value(d, CH_COOLANT), ui_us() ? "%.0f°F" : "%.0f°C");
    ui_set_color(water, 0, LV_STYLE_TEXT_COLOR, v[CH_COOLANT] >= COOLANT_HOT ? HEX(0xFF2A2A) : HEX(0x86CCFF));
}

const face_t face_race = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_GEAR) | BIT_OF(CH_FUEL) | BIT_OF(CH_COOLANT),
    false, create, update, {ART_carbon}};
