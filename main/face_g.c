// G meter from the board's own accelerometer. Tap to zero it on level ground.
#include "face.h"
#include "slide.h"

#define R_ONE_G 176 // pixels from the center for 1 g

static lv_obj_t *dot, *total;

static void on_tap(lv_event_t *e)
{
    (void)e;
    if (slide_active()) return; // the end of a swipe
    app_zero_g();
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_instrument); // rings at 0.25, 0.5, 0.75 and 1 g
    ui_text(scr, MID, MID - 154, 100, &race_20, lv_color_white(), "FRONT");
    ui_text(scr, MID, MID + 154, 100, &race_20, lv_color_white(), "REAR");
    ui_text(scr, MID - 134, MID - 16, 80, &race_20, lv_color_white(), "LEFT");
    ui_text(scr, MID + 132, MID - 16, 80, &race_20, lv_color_white(), "RIGHT");
    dot = ui_box(scr, MID - 15, MID - 15, 30, 30, 15, HEX(0xFFE600));
    lv_obj_set_style_border_width(dot, 3, 0);
    lv_obj_set_style_border_color(dot, lv_color_white(), 0);
    total = ui_text(scr, MID, MID + 66, 140, &race_32, lv_color_white(), "");
    lv_obj_add_event_cb(scr, on_tap, LV_EVENT_SHORT_CLICKED, NULL);
}

static void update(const gauge_data_t *d)
{
    // The dot moves the way the car accelerates: forward is up.
    float g = hypotf(d->g_right, d->g_forward);
    float k = g > 1 ? R_ONE_G / g : R_ONE_G;
    lv_obj_set_pos(dot, MID - 15 + lroundf(d->g_right * k), MID - 15 - lroundf(d->g_forward * k));
    ui_set_number(total, g, "%.2f G");
}

const face_t face_g = {0, true, create, update, {ART_instrument}};
