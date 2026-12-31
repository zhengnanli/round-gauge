// A white porcelain dial with a yellow middle for the speed. When the car stands, the middle shows the four tires.
#include "face.h"

#define START 135.0f // dial angle at 0
#define SWEEP 270.0f
#define LABELS 14
#define INK HEX(0x1B1D21)
#define SOFT HEX(0x8A8D94)
#define YELLOW HEX(0xFFC917)
#define RED HEX(0xD81F2A)
#define DISC 196        // the diameter of the middle
#define STANDS_MS 1500

static lv_obj_t *marks, *labels[LABELS], *disc, *driving, *standing, *number, *unit, *tires[4], *tire_unit;
static int top, limit; // the end of the scale; the speed limit in its units
static needle_t speed = {.cx = MID, .cy = MID, .tail = -DISC / 2 - 5, .tip = 148, .width = 10, .angle = START};

static float angle_of(float v) { return START + SWEEP * LV_CLAMP(0, v, top) / top; }

static void draw(lv_layer_t *layer)
{
    for (int v = 0; v <= top; v += ui_us() ? 2 : 5) {
        const bool big = v % 20 == 0, half = v % 10 == 0;
        ui_radial(layer, angle_of(v), big ? 196 : half ? 200 : 206, 214, big ? 4 : 2, big ? INK : SOFT);
    }
    if (limit <= 0 || limit >= top) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = RED, d.width = 6, d.center.x = d.center.y = MID, d.radius = 225;
    d.start_angle = angle_of(limit), d.end_angle = START + SWEEP;
    lv_draw_arc(layer, &d);
}

static lv_obj_t *group(lv_obj_t *scr)
{
    lv_obj_t *o = ui_box(scr, MID - DISC / 2, MID - DISC / 2, DISC, DISC, 0, lv_color_black());
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    return o;
}

static void create(lv_obj_t *scr)
{
    const int half = DISC / 2;
    ui_picture(scr, ART_porcelain);
    marks = ui_canvas(scr, draw);
    for (int i = 0; i < LABELS; i++) labels[i] = ui_text(scr, MID, MID, 60, &inter_24, INK, "");
    disc = ui_box(scr, MID - half, MID - half, DISC, DISC, half, YELLOW);
    driving = group(scr), standing = group(scr);
    number = ui_text(driving, half, half - 6, DISC, &inter_84, INK, "");
    unit = ui_text(driving, half, half + 50, 100, &inter_17, INK, "");
    // As seen from above: the front is at the top
    for (int i = 0; i < 4; i++) tires[i] = ui_text(standing, half + (i % 2 ? 42 : -42), half + (i < 2 ? -34 : 12), 80, &inter_34, INK, "");
    ui_box(standing, half - 1, half - 54, 2, 84, 1, INK);
    ui_box(standing, half - 74, half - 12, 148, 2, 1, INK);
    tire_unit = ui_text(standing, half, half + 52, 100, &inter_17, INK, "");
    speed.color = INK;
    ui_needle(scr, &speed);
}

static void show_scale(int most, int new_limit)
{
    if (top == most && limit == new_limit) return;
    limit = new_limit;
    lv_obj_invalidate(marks);
    if (top == most) return;
    top = most;
    for (int i = 0; i < LABELS; i++) {
        int x, y;
        char s[12] = "";
        ui_point(angle_of(i * 20), 170, &x, &y);
        if (i * 20 <= top) snprintf(s, sizeof s, "%d", i * 20);
        lv_obj_set_pos(labels[i], x - 30, y - lv_font_get_line_height(&inter_24) / 2);
        ui_set_text(labels[i], s);
    }
}

static void update(const gauge_data_t *d)
{
    static uint32_t moved;
    show_scale(ui_us() ? 160 : 260, ui_limit(d->limit));
    const float v = ui_value(d, CH_SPEED);
    ui_needle_to(&speed, angle_of(isnan(v) ? 0 : v));
    ui_set_channel(number, d, CH_SPEED);
    ui_set_text(unit, ui_unit(CH_SPEED));

    bool known = false;
    for (int i = 0; i < 4; i++) {
        const channel_t ch = CH_TIRE_FL + i;
        known = known || !isnan(d->v[ch]);
        ui_set_channel(tires[i], d, ch);
        ui_set_color(tires[i], LV_PART_MAIN, LV_STYLE_TEXT_COLOR, d->v[ch] < TIRE_LOW ? RED : INK);
    }
    ui_set_text(tire_unit, ui_unit(CH_TIRE_FL));
    if (d->v[CH_SPEED] != 0) moved = lv_tick_get(); // also when it is not known
    const bool stands = known && lv_tick_elaps(moved) >= STANDS_MS;
    if (lv_obj_has_flag(standing, LV_OBJ_FLAG_HIDDEN) == stands) lv_obj_set_flag(standing, LV_OBJ_FLAG_HIDDEN, !stands);
    if (lv_obj_has_flag(driving, LV_OBJ_FLAG_HIDDEN) != stands) lv_obj_set_flag(driving, LV_OBJ_FLAG_HIDDEN, stands);
    const bool over = ui_over(d);
    ui_set_color(disc, LV_PART_MAIN, LV_STYLE_BG_COLOR, over ? RED : YELLOW);
    ui_set_color(number, LV_PART_MAIN, LV_STYLE_TEXT_COLOR, over ? lv_color_white() : INK);
    ui_set_color(unit, LV_PART_MAIN, LV_STYLE_TEXT_COLOR, over ? lv_color_white() : INK);
}

// The tires change slowly: those that are read for the log on all faces are enough here
const face_t face_dial = {BIT_OF(CH_SPEED) | BIT_OF(CH_RPM), false, create, update, {ART_porcelain}};
