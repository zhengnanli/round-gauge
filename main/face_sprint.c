// 0 to 60 mph (or 0 to 100 km/h) and the way to a stop, with the best of all drives.
#include "face.h"

static lv_obj_t *title, *state, *seconds, *best_seconds, *stop, *best_stop, *speed;

static void create(lv_obj_t *scr)
{
    ui_ring(scr, 456, 6, HEX(0xFF3FA4));
    title = ui_text(scr, MID, 70, 260, &race_32, HEX(0xFFC24F), "");
    state = ui_text(scr, MID, 110, 300, &race_20, HEX(0x40F4FF), "");
    seconds = ui_text(scr, MID, 190, 400, &race_104, lv_color_white(), "");
    best_seconds = ui_text(scr, MID, 262, 300, &race_20, HEX(0xFFC24F), "");
    stop = ui_text(scr, MID, 316, 320, &race_32, lv_color_white(), "");
    best_stop = ui_text(scr, MID, 350, 300, &race_20, HEX(0xFFC24F), "");
    speed = ui_text(scr, MID, 402, 200, &race_20, HEX(0xB9C3DE), "");
}

static void way(char *out, size_t size, const char *before, float meters)
{
    if (isnan(meters)) snprintf(out, size, "%s--", before);
    else snprintf(out, size, "%s%.0f %s", before, ui_us() ? meters / 0.3048f : meters, ui_us() ? "ft" : "m");
}

static void update(const gauge_data_t *d)
{
    static const char *const states[] = {"Stop the car first", "Ready", "Go!", "Done", "Braking", "Stopped"};
    char text[48];
    const sprint_t *s = &d->sprint;
    ui_set_text(title, ui_us() ? "0 - 60 mph" : "0 - 100 km/h");
    ui_set_text(state, d->link != LINK_LIVE ? "No car data" : states[s->state]);
    ui_set_number(seconds, s->state == SPRINT_RUN ? s->running : s->last.seconds, "%.1f");
    if (isnan(s->best.seconds)) snprintf(text, sizeof text, "Best --");
    else snprintf(text, sizeof text, "Best %.1f s", s->best.seconds);
    ui_set_text(best_seconds, text);
    way(text, sizeof text, "Stop ", s->last.meters);
    ui_set_text(stop, text);
    way(text, sizeof text, "Best ", s->best.meters);
    ui_set_text(best_stop, text);
    if (isnan(d->v[CH_SPEED])) snprintf(text, sizeof text, "-- %s", ui_unit(CH_SPEED));
    else snprintf(text, sizeof text, "%.0f %s", ui_value(d, CH_SPEED), ui_unit(CH_SPEED));
    ui_set_text(speed, text);
}

const face_t face_sprint = {BIT_OF(CH_SPEED), true, create, update, {ART_NONE}};
