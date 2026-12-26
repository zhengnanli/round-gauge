// A night drive as in a game of the 1980s. The lines of the road move with the speed.
#include "face.h"

#define BIG 4 // one pixel of the picture
#define BLOCKS 16
#define HEARTS 5
#define LINES 5
#define HORIZON 248

static lv_obj_t *blocks[BLOCKS], *speed, *shadow, *unit, *rpm, *gear, *lines[LINES], *hearts[HEARTS][3];
static float road;

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_pixel);
    for (int i = 0; i < LINES; i++) lines[i] = ui_box(scr, MID, HORIZON, BIG, BIG, 0, HEX(0xFFE9A0));
    // The lines go under the car: its part of the picture again, on top of them
    lv_obj_t *car = ui_box(scr, 179, 320, 104, 60, 0, lv_color_black());
    lv_obj_t *copy = lv_image_create(car);
    lv_image_set_src(copy, art(ART_pixel));
    lv_obj_set_pos(copy, -179, -320);
    rpm = ui_text(scr, MID, 44, 200, &pixel_16, HEX(0x5CE8FF), "");
    for (int i = 0; i < BLOCKS; i++) blocks[i] = ui_box(scr, MID - 126 + i * 16, 62, 12, 20, 0, HEX(0x2A1454));
    shadow = ui_text(scr, MID + 6, 134 + 6, 300, &pixel_64, HEX(0x0B0826), "");
    speed = ui_text(scr, MID + 2, 134, 300, &pixel_64, lv_color_white(), "");
    unit = ui_text(scr, MID - 48, 188, 120, &pixel_16, HEX(0xFFD35A), "");
    gear = ui_text(scr, MID + 58, 188, 120, &pixel_16, HEX(0xFF6AC8), "");
    for (int i = 0; i < HEARTS; i++) { // fuel
        const int x = MID - 88 + i * 36, y = 404;
        hearts[i][0] = ui_box(scr, x, y + 4, 28, 8, 0, lv_color_white());
        hearts[i][1] = ui_box(scr, x + 4, y, 8, 20, 0, lv_color_white());
        hearts[i][2] = ui_box(scr, x + 16, y, 8, 20, 0, lv_color_white());
        // the point of the heart belongs to the middle
        lv_obj_t *middle = ui_box(scr, x + 8, y + 12, 12, 8, 0, lv_color_white());
        lv_obj_t *point = ui_box(scr, x + 12, y + 20, 4, 4, 0, lv_color_white());
        lv_obj_set_user_data(hearts[i][0], middle);
        lv_obj_set_user_data(middle, point);
    }
}

static void update(const gauge_data_t *d)
{
    const float *v = d->v;
    const int lit = isnan(v[CH_RPM]) ? 0 : (int)(v[CH_RPM] * BLOCKS / 8000 + 0.5f);
    for (int i = 0; i < BLOCKS; i++)
        ui_set_color(blocks[i], 0, LV_STYLE_BG_COLOR, i >= lit ? HEX(0x2A1454) : i < 8 ? HEX(0x3FE08A) : i < 12 ? HEX(0xFFD35A) : HEX(0xFF3B5C));
    if (v[CH_SPEED] > 0) road = fmodf(road + v[CH_SPEED] / 1500, 1);
    for (int i = 0; i < LINES; i++) {
        // From the horizon to the viewer; near things pass faster
        const float t = powf((i + road) / LINES, 2.2f), end = powf((i + road + 0.45f) / LINES, 2.2f);
        const int y = HORIZON + (int)(t * 218 / BIG) * BIG, h = LV_MAX(1, (int)((end - t) * 218 / BIG)) * BIG, w = (1 + (int)(t * 3)) * BIG;
        lv_obj_set_pos(lines[i], 231 - w / BIG / 2 * BIG, y);
        lv_obj_set_size(lines[i], w, h);
    }
    ui_set_channel(shadow, d, CH_SPEED);
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(unit, ui_us() ? "MPH" : "KM/H");
    ui_set_number(rpm, v[CH_RPM], "RPM %.0f");
    if (v[CH_GEAR] > 0) ui_set_number(gear, v[CH_GEAR], "GEAR%.0f");
    else ui_set_text(gear, "");
    for (int i = 0; i < HEARTS; i++) {
        const lv_color_t c = v[CH_FUEL] > i * 20 ? HEX(0xFF3B5C) : HEX(0x4A4964);
        lv_obj_t *middle = lv_obj_get_user_data(hearts[i][0]);
        for (int k = 0; k < 3; k++) ui_set_color(hearts[i][k], 0, LV_STYLE_BG_COLOR, c);
        ui_set_color(middle, 0, LV_STYLE_BG_COLOR, c);
        ui_set_color(lv_obj_get_user_data(middle), 0, LV_STYLE_BG_COLOR, c);
    }
}

const face_t face_pixel = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_GEAR) | BIT_OF(CH_FUEL), false, create, update, {ART_pixel}};
