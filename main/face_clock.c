// Analog clock from the board's real-time clock.
#include "face.h"

#define SILVER HEX(0xE8EEFA)
#define ORANGE HEX(0xFF7A3D)

static lv_obj_t *hands, *digital;
static int hour = -1, minute, second;

static void draw_hands(lv_layer_t *layer)
{
    if (hour < 0) return;
    const float h = (hour % 12 + minute / 60.0f) * 30 - 90, m = (minute + second / 60.0f) * 6 - 90;
    // Dark edge, polished body, luminous insert
    ui_radial(layer, h, -26, 112, 16, HEX(0x050A18));
    ui_radial(layer, h, -24, 110, 12, SILVER);
    ui_radial(layer, h, 34, 100, 5, HEX(0x6FE0C8));
    ui_radial(layer, m, -26, 180, 11, HEX(0x050A18));
    ui_radial(layer, m, -24, 178, 7, SILVER);
    ui_radial(layer, m, 34, 168, 3, HEX(0x6FE0C8));
    ui_radial(layer, second * 6 - 90, -44, 196, 3, ORANGE);
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_watch);
    for (int i = 1; i <= 12; i++) {
        int x, y;
        char s[4];
        ui_point(i * 30 - 90, 174, &x, &y);
        snprintf(s, sizeof s, "%d", i);
        ui_text(scr, x, y, 60, &inter_34, SILVER, s);
    }
    digital = ui_text(scr, MID, 318, 160, &race_20, ORANGE, "");
    hands = ui_canvas(scr, draw_hands);
    ui_box(scr, MID - 10, MID - 10, 20, 20, 10, SILVER);
    ui_box(scr, MID - 4, MID - 4, 8, 8, 4, ORANGE);
}

static void update(const gauge_data_t *d)
{
    char s[24] = "--:--";
    if (d->hour == hour && d->minute == minute && d->second == second && lv_label_get_text(digital)[0]) return;
    hour = d->hour, minute = d->minute, second = d->second;
    if (hour >= 0) snprintf(s, sizeof s, "%02d:%02d", hour, minute);
    ui_set_text(digital, s);
    lv_obj_invalidate(hands);
}

const face_t face_clock = {0, true, create, update, {ART_watch}};
