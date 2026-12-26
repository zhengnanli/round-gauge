// Speed in the moon over a mountain lake, engine speed on the left arc, boost on the right arc.
#include "face.h"

#define RPM_MAX 7000
#define BOOST_MAX 160 // kPa
#define ORANGE HEX(0xF5A55A)
#define BLUE HEX(0x7FA8FF)
#define RED HEX(0xE5283C)
#define INK HEX(0x17120F)
#define DIM HEX(0xC9C6E0)

static lv_obj_t *arc_rpm, *arc_boost, *speed, *seal, *gear;
static lv_obj_t *rpm, *boost, *coolant, *dot, *status, *volts, *speed_unit, *boost_unit;

static lv_obj_t *arc(lv_obj_t *scr, int start, int end, int max, lv_arc_mode_t mode, lv_color_t color)
{
    lv_obj_t *a = lv_arc_create(scr);
    lv_obj_set_size(a, 438, 438);
    lv_obj_center(a);
    lv_arc_set_bg_angles(a, start, end);
    lv_arc_set_mode(a, mode);
    lv_arc_set_range(a, 0, max);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, 16, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, 16, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, HEX(0x231F55), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, color, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_moonrise);
    speed = ui_text(scr, MID, 138, 180, &inter_84, INK, "--");
    speed_unit = ui_text(scr, MID, 190, 100, &inter_17, INK, "");

    seal = ui_box(scr, 332, 134, 46, 50, 8, RED);
    gear = ui_text(seal, 23, 25, 46, &inter_34, lv_color_white(), "");

    lv_obj_t *tile = ui_box(scr, 73, 284, 320, 78, 16, HEX(0x0A0A14));
    lv_obj_set_style_bg_opa(tile, LV_OPA_80, 0);
    lv_obj_set_style_border_width(tile, 1, 0);
    lv_obj_set_style_border_color(tile, HEX(0x33305A), 0);
    rpm = ui_text(tile, 60, 32, 106, &inter_34, lv_color_white(), "--");
    boost = ui_text(tile, 163, 32, 96, &inter_34, lv_color_white(), "--");
    coolant = ui_text(tile, 262, 32, 96, &inter_34, lv_color_white(), "--");
    ui_text(tile, 60, 63, 106, &inter_17, ORANGE, "RPM");
    boost_unit = ui_text(tile, 163, 63, 100, &inter_17, BLUE, "");
    ui_text(tile, 262, 63, 96, &inter_17, ORANGE, "COOLANT");

    dot = ui_box(scr, 146, 379, 10, 10, LV_RADIUS_CIRCLE, DIM);
    status = ui_text(scr, 212, 384, 100, &inter_17, DIM, "");
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_LEFT, 0);
    volts = ui_text(scr, 300, 384, 70, &inter_17, lv_color_white(), "");

    arc_rpm = arc(scr, 140, 250, RPM_MAX, LV_ARC_MODE_NORMAL, ORANGE);
    arc_boost = arc(scr, 290, 40, BOOST_MAX, LV_ARC_MODE_REVERSE, BLUE);
}

static int bar(float v, int max) { return isnan(v) || v < 0 ? 0 : v > max ? max : (int)v; }

static void update(const gauge_data_t *d)
{
    static const char *const names[] = {"Scanning", "Connecting", "Not OBD", "No ECU", "Live"};
    const float *v = d->v;
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(speed_unit, ui_unit(CH_SPEED));
    ui_set_text(boost_unit, ui_us() ? "BOOST psi" : "BOOST kPa");
    ui_set_number(rpm, v[CH_RPM], "%.0f");
    ui_set_channel(boost, d, CH_BOOST);
    ui_set_number(coolant, ui_value(d, CH_COOLANT), "%.0f°");
    ui_set_number(gear, v[CH_GEAR], "%.0f");
    lv_obj_set_flag(seal, LV_OBJ_FLAG_HIDDEN, !(v[CH_GEAR] > 0));
    if (isnan(v[CH_VOLTS])) ui_set_text(volts, "");
    else ui_set_number(volts, v[CH_VOLTS], "%.1f V");
    lv_arc_set_value(arc_rpm, bar(v[CH_RPM], RPM_MAX));
    lv_arc_set_value(arc_boost, bar(v[CH_BOOST], BOOST_MAX));
    ui_set_color(arc_rpm, LV_PART_INDICATOR, LV_STYLE_ARC_COLOR, v[CH_RPM] >= RPM_RED ? RED : ORANGE);
    ui_set_color(coolant, 0, LV_STYLE_TEXT_COLOR, v[CH_COOLANT] >= COOLANT_HOT ? RED : lv_color_white());
    ui_set_text(status, names[d->link]);
    ui_set_color(dot, 0, LV_STYLE_BG_COLOR, d->link == LINK_LIVE ? HEX(0x46D36B) : d->link == LINK_NO_ECU || d->link == LINK_NOT_OBD ? RED : DIM);
}

const face_t face_sunset = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_BOOST) | BIT_OF(CH_COOLANT) | BIT_OF(CH_VOLTS) | BIT_OF(CH_GEAR),
    true, create, update, {ART_moonrise}};
