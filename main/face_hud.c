// Head-up display of a jet: the horizon follows the forces on the car.
#include "face.h"

#define GREEN HEX(0x4DFF9E)
#define DIM HEX(0x1F8F5C)
#define AMBER HEX(0xFFB83F)
#define STEP 44 // pixels between the lines of the ladder

static lv_obj_t *layer_, *speed, *speed_unit, *rpm, *force, *gear, *values[3], *names[3];
static float roll, pitch, v_speed, v_rpm, throttle;

static void draw_number(lv_layer_t *layer, int x, int y, int v, lv_text_align_t align)
{
    char s[12];
    snprintf(s, sizeof s, "%d", v);
    lv_draw_label_dsc_t t;
    lv_draw_label_dsc_init(&t);
    t.font = &inter_17, t.color = DIM, t.align = align;
    t.text = s, t.text_local = 1;
    const lv_area_t a = {x, y - 10, x + 47, y + 10};
    lv_draw_label(layer, &t, &a);
}

// A scale that runs past the box with the number; side: -1 left, 1 right.
static void draw_tape(lv_layer_t *layer, int side, float value, int step, float pixels)
{
    const int x = MID + side * 118;
    for (int k = ceilf((value - 100 / pixels) / step); k * step <= value + 100 / pixels; k++) {
        const float y = MID - (k * step - value) * pixels;
        if (k < 0 || fabsf(y - MID) < 27) continue;
        const bool big = k % 2 == 0;
        ui_line(layer, x, y, x + side * (big ? 14 : 8), y, 2, big ? GREEN : DIM);
        if (big) draw_number(layer, side < 0 ? x - 65 : x + 18, y, side < 0 ? k * step : k * step / 100, side < 0 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT);
    }
}

static void draw(lv_layer_t *layer)
{
    const float c = cosf(roll), s = sinf(roll);
    for (int k = -3; k <= 3; k++) {
        const float up = k * STEP - pitch;
        if (fabsf(up) > 118) continue;
        const int in = k ? 24 : 34, out = k ? 66 : 100;
        for (int side = -1; side <= 1; side += 2) {
            const float x0 = side * in, x1 = side * out, tick = k > 0 ? 9 : -9;
            const int parts = k < 0 ? 4 : 1; // dashed below the horizon
            for (int p = 0; p < parts; p++) {
                const float a = x0 + (x1 - x0) * p / parts, b = x0 + (x1 - x0) * (p + (parts > 1 ? 0.55f : 1)) / parts;
                ui_line(layer, MID + a * c + up * s, MID + a * s - up * c, MID + b * c + up * s, MID + b * s - up * c, k ? 2 : 3, k ? DIM : GREEN);
            }
            if (k) ui_line(layer, MID + x1 * c + up * s, MID + x1 * s - up * c, MID + x1 * c + (up - tick) * s, MID + x1 * s - (up - tick) * c, 2, DIM);
        }
    }
    draw_tape(layer, -1, v_speed, 10, 2.6f);
    draw_tape(layer, 1, v_rpm, 500, 0.05f);
    for (int a = -60; a <= 60; a += 15) ui_radial(layer, a - 90, 200, a % 30 ? 206 : 212, 2, DIM); // roll scale
    const float at = roll * 180 / (float)M_PI - 90;
    ui_radial(layer, at, 184, 197, 5, GREEN);
    for (int i = 0; i < 24; i++) // throttle, along the bottom
        ui_radial(layer, 126 - i * 72.0f / 23, 208, 219, 5, i < throttle * 24 / 100 ? GREEN : HEX(0x123A2A));
}

static lv_obj_t *box(lv_obj_t *scr, int cx, int w)
{
    lv_obj_t *b = ui_box(scr, cx - w / 2, MID - 21, w, 42, 4, HEX(0x04110D));
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, GREEN, 0);
    return ui_text(b, w / 2, 20, w, &inter_34, GREEN, "");
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_hud);
    layer_ = ui_canvas(scr, draw);
    // The aircraft: a circle with two wings and a fin
    lv_obj_t *ring = ui_box(scr, MID - 9, MID - 9, 18, 18, 9, lv_color_black());
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ring, 3, 0);
    lv_obj_set_style_border_color(ring, GREEN, 0);
    ui_box(scr, MID - 27, MID - 1, 18, 3, 0, GREEN);
    ui_box(scr, MID + 9, MID - 1, 18, 3, 0, GREEN);
    ui_box(scr, MID - 1, MID - 20, 3, 11, 0, GREEN);
    speed = box(scr, 66, 84);
    rpm = box(scr, 392, 104);
    speed_unit = ui_text(scr, 74, 272, 80, &inter_17, GREEN, "");
    ui_text(scr, 392, 272, 80, &inter_17, GREEN, "RPM");
    force = ui_text(scr, MID - 44, 78, 90, &inter_17, GREEN, "");
    gear = ui_text(scr, MID + 48, 78, 70, &inter_17, GREEN, "");
    for (int i = 0; i < 3; i++) {
        values[i] = ui_text(scr, MID + (i - 1) * 84, 372, 90, &race_20, GREEN, "");
        names[i] = ui_text(scr, MID + (i - 1) * 84, 396, 90, &inter_17, DIM, "");
    }
}

static bool follow(float *v, float to, float least)
{
    const float next = ui_ease(*v / least, to / least) * least; // steps below "least" are not worth a new picture
    if (fabsf(next - *v) < least * 0.05f) return false;
    *v = next;
    return true;
}

static void update(const gauge_data_t *d)
{
    const float *v = d->v;
    bool changed = follow(&roll, LV_CLAMP(-0.6f, d->g_right * 0.6f, 0.6f), 0.02f);
    changed |= follow(&pitch, LV_CLAMP(-90, d->g_forward * 90, 90), 2);
    changed |= follow(&v_speed, ui_value(d, CH_SPEED), 0.5f);
    changed |= follow(&v_rpm, v[CH_RPM], 20);
    changed |= follow(&throttle, v[CH_THROTTLE], 2);
    if (changed) lv_obj_invalidate(layer_);
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_number(rpm, v[CH_RPM], "%.0f");
    ui_set_color(rpm, 0, LV_STYLE_TEXT_COLOR, v[CH_RPM] >= RPM_RED ? AMBER : GREEN);
    ui_set_text(speed_unit, ui_unit(CH_SPEED));
    ui_set_number(force, hypotf(d->g_right, d->g_forward), "G %.1f");
    if (v[CH_GEAR] > 0) ui_set_number(gear, v[CH_GEAR], "GEAR %.0f");
    else ui_set_text(gear, "GEAR -");
    ui_set_number(values[0], v[CH_FUEL], "%.0f%%");
    ui_color_fuel(values[0], d, GREEN);
    ui_set_channel(values[1], d, CH_BOOST);
    ui_set_number(values[2], ui_value(d, CH_COOLANT), "%.0f°");
    ui_set_color(values[2], 0, LV_STYLE_TEXT_COLOR, v[CH_COOLANT] >= COOLANT_HOT ? AMBER : GREEN);
    ui_set_text(names[0], "FUEL");
    ui_set_text(names[1], ui_unit(CH_BOOST));
    ui_set_text(names[2], "WATER");
}

const face_t face_hud = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_THROTTLE) | BIT_OF(CH_GEAR) | BIT_OF(CH_FUEL) | BIT_OF(CH_BOOST) | BIT_OF(CH_COOLANT),
    false, create, update, {ART_hud}};
