// Boost: a compressor wheel that spins with the engine, and a scale around it.
#include "face.h"

#define START 135.0f
#define SWEEP 270.0f
// The scale: -100 to 200 kPa, or -20 to 40 psi
#define LOW (ui_us() ? -20.0f : -100.0f)
#define HIGH (-2 * LOW)
#define MARKS 60
#define ZERO 20 // the mark at 0 kPa
#define WHEEL 190

static lv_obj_t *scale, *wheel, *names[7], *value, *unit, *speed;
static float shown, turn;
static int lit, position;

static lv_color_t zone(int i)
{
    return i < ZERO ? HEX(0x3FA9FF) : i < 48 ? lv_color_mix(HEX(0xFF6A1F), HEX(0xFFD23F), (i - ZERO) * 255 / 28) : HEX(0xFF2D2D);
}

static void draw(lv_layer_t *layer)
{
    for (int i = 0; i < MARKS; i++) { // the marks fill up from zero, to both sides
        const bool on = i < ZERO ? i >= lit : i < lit;
        ui_radial(layer, START + SWEEP * (i + 0.5f) / MARKS, 196, 219, 7, on ? zone(i) : HEX(0x232833));
    }
    for (int i = 0; i <= 6; i++) ui_radial(layer, START + SWEEP * i / 6, 184, 192, 3, HEX(0xAEB9CC));
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_turbo);
    // One tall picture holds all positions of the wheel; a small window shows one of them.
    lv_obj_t *window = ui_box(scr, MID - WHEEL / 2, MID - WHEEL / 2, WHEEL, WHEEL, 0, lv_color_black());
    wheel = lv_image_create(window);
    lv_image_set_src(wheel, art(ART_wheel));
    scale = ui_canvas(scr, draw);
    for (int i = 0; i <= 6; i++) {
        int x, y;
        ui_point(START + SWEEP * i / 6, i == 0 || i == 6 ? 158 : 160, &x, &y);
        names[i] = ui_text(scr, x, y, 60, &inter_17, HEX(0xD5DEEE), "");
    }
    value = ui_text(scr, MID, 382, 150, &race_32, lv_color_white(), "");
    unit = ui_text(scr, MID, 409, 130, &inter_17, HEX(0xFFB03F), "");
    speed = ui_text(scr, MID, 436, 170, &race_20, HEX(0xD5DEEE), "");
}

static void update(const gauge_data_t *d)
{
    const float boost = ui_value(d, CH_BOOST), rpm = d->v[CH_RPM];
    const float to = isnan(boost) ? 0 : LV_CLAMP(LOW, boost, HIGH);
    shown = ui_ease(shown / HIGH * 200, to / HIGH * 200) * HIGH / 200;
    const int marks = lroundf((shown - LOW) * MARKS / (HIGH - LOW));
    if (marks != lit) ui_ring_changed(scale, START + SWEEP * lit / MARKS, START + SWEEP * marks / MARKS, 196, 219), lit = marks;
    // Not the true speed, which no eye could follow: faster with more boost
    if (rpm > 0) turn += 0.25f + rpm / 8000 + (shown > 0 ? shown / HIGH * 2.5f : 0);
    if (turn >= 6) turn = fmodf(turn, 6);
    if ((int)turn != position) position = turn, lv_obj_set_y(wheel, -position * WHEEL);
    for (int i = 0; i <= 6; i++) ui_set_number(names[i], LOW + i * (HIGH - LOW) / 6, "%.0f");
    ui_set_channel(value, d, CH_BOOST);
    ui_set_text(unit, ui_us() ? "BOOST psi" : "BOOST kPa");
    ui_set_number(speed, ui_value(d, CH_SPEED), ui_us() ? "%.0f mph" : "%.0f km/h");
}

const face_t face_turbo = {BIT_OF(CH_BOOST) | BIT_OF(CH_RPM) | BIT_OF(CH_SPEED), false, create, update, {ART_turbo, ART_wheel}};
