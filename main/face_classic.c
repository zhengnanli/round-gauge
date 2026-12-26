// Enamel dial of the 1960s: a needle for the speed, a small one for the engine speed.
#include "face.h"

#define START 150.0f // dial angle at 0
#define SWEEP 240.0f
#define LABELS 14
#define INK HEX(0x23180F)
#define RED HEX(0xC22A1E)
#define SMALL_Y 334

static lv_obj_t *marks, *labels[LABELS], *digits, *unit;
static int top; // the end of the scale
static needle_t speed = {.cx = MID, .cy = MID, .tail = 44, .tip = 186, .width = 13, .angle = START},
                rpm = {.cx = MID, .cy = SMALL_Y, .tail = 12, .tip = 44, .width = 6, .angle = START};

static void draw(lv_layer_t *layer)
{
    for (int v = 0; v <= top; v += 5) {
        const bool big = v % 20 == 0;
        ui_radial(layer, START + SWEEP * v / top, big ? 190 : v % 10 ? 203 : 198, 211, big ? 5 : 2, INK);
    }
    for (int k = 0; k <= 8; k++) {
        const float a = (START + SWEEP * k / 8) * (float)M_PI / 180, c = cosf(a), s = sinf(a);
        ui_line(layer, MID + 48 * c, SMALL_Y + 48 * s, MID + 56 * c, SMALL_Y + 56 * s, 3, k >= 6 ? RED : INK);
    }
}

static void create(lv_obj_t *scr)
{
    ui_picture(scr, ART_classic);
    marks = ui_canvas(scr, draw);
    for (int i = 0; i < LABELS; i++) labels[i] = ui_text(scr, MID, MID, 60, &race_20, INK, "");
    digits = ui_text(scr, MID, 151, 84, &race_20, HEX(0xFFF3D6), "");
    unit = ui_text(scr, MID, 186, 100, &inter_17, RED, "");
    ui_text(scr, MID, SMALL_Y + 34, 60, &inter_17, INK, "x1000");
    speed.color = RED, rpm.color = INK;
    ui_needle(scr, &rpm);
    ui_box(scr, MID - 6, SMALL_Y - 6, 12, 12, 6, INK);
    ui_needle(scr, &speed);
    lv_obj_t *cap = ui_box(scr, MID - 19, MID - 19, 38, 38, 19, HEX(0x17130F));
    lv_obj_set_style_border_width(cap, 3, 0);
    lv_obj_set_style_border_color(cap, HEX(0xC9CDD6), 0);
}

static void update(const gauge_data_t *d)
{
    if (top != (ui_us() ? 160 : 260)) {
        top = ui_us() ? 160 : 260;
        for (int i = 0; i < LABELS; i++) {
            int x, y;
            char s[8] = "";
            ui_point(START + SWEEP * i * 20 / top, 168, &x, &y);
            if (i * 20 <= top) snprintf(s, sizeof s, "%d", i * 20);
            lv_obj_set_pos(labels[i], x - 30, y - lv_font_get_line_height(&race_20) / 2);
            ui_set_text(labels[i], s);
        }
        lv_obj_invalidate(marks);
    }
    const float v = ui_value(d, CH_SPEED), r = d->v[CH_RPM];
    ui_needle_to(&speed, START + SWEEP * (isnan(v) ? 0 : LV_CLAMP(0, v, top)) / top);
    ui_needle_to(&rpm, START + SWEEP * (isnan(r) ? 0 : LV_CLAMP(0, r, 8000)) / 8000);
    ui_set_channel(digits, d, CH_SPEED);
    ui_set_text(unit, ui_unit(CH_SPEED));
}

const face_t face_classic = {BIT_OF(CH_SPEED) | BIT_OF(CH_RPM), false, create, update, {ART_classic}};
