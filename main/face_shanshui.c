// Chinese blue-green landscape: the engine speed fills the lacquer ring with gold.
#include "face.h"

#define MARKS 54
#define INK HEX(0x2A1C12)
#define CINNABAR HEX(0xA8261A)

static lv_obj_t *marks, *speed, *unit, *values[3], *names[3];
static int lit;

static void draw(lv_layer_t *layer)
{
    for (int i = 0; i < lit; i++)
        ui_radial(layer, 135 + (i + 0.5f) * 270 / MARKS, 208, 226, 9, i >= MARKS * RPM_RED / 8000 ? HEX(0xFF4A2E) : HEX(0xFFD36B));
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_shanshui);
    marks = ui_canvas(scr, draw);
    speed = ui_text(scr, MID, 144, 220, &inter_84, INK, "");
    unit = ui_text(scr, MID, 198, 100, &inter_17, CINNABAR, "");
    for (int i = 0; i < 3; i++) {
        const int x = MID + (i - 1) * 86, y = i == 1 ? 366 : 358;
        values[i] = ui_text(scr, x, y, 90, &race_20, INK, "");
        names[i] = ui_text(scr, x, y + 23, 90, &inter_17, CINNABAR, "");
    }
}

static void update(const gauge_data_t *d)
{
    const float rpm = d->v[CH_RPM];
    const int n = isnan(rpm) ? 0 : LV_CLAMP(0, (int)(rpm * MARKS / 8000 + 0.5f), MARKS);
    if (n != lit) ui_ring_changed(marks, 135 + lit * 270.0f / MARKS, 135 + n * 270.0f / MARKS, 208, 226), lit = n;
    ui_set_channel(speed, d, CH_SPEED);
    ui_set_text(unit, ui_unit(CH_SPEED));
    ui_set_channel(values[0], d, CH_BOOST);
    ui_set_number(values[1], rpm, "%.0f");
    ui_set_number(values[2], ui_value(d, CH_COOLANT), "%.0f°");
    ui_set_text(names[0], ui_unit(CH_BOOST));
    ui_set_text(names[1], "rpm");
    ui_set_text(names[2], "water");
}

const face_t face_shanshui = {
    BIT_OF(CH_SPEED) | BIT_OF(CH_RPM) | BIT_OF(CH_BOOST) | BIT_OF(CH_COOLANT), false, create, update, {ART_shanshui}};
