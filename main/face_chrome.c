// A ring of polished metal around the speed, and a bar for the boost and the vacuum. The ring turns green while the engine
// brakes the car, and red above the speed limit.
#include "face.h"

#define BAR_Y 330
#define BAR_HALF 112
#define BAR_HIGH 14
#define BOOST_MOST 150.0f  // kPa
#define VACUUM_MOST 80.0f
#define BRAKES 69.0f       // kPa of vacuum. In a logged drive a Mustang EcoBoost had 60 to 65 at idle, and 71 to 79 while it slowed the car

#define SILVER 0xE4EAF5
#define GREEN 0x2BD576
#define RED 0xFF2E2E
#define ORANGE 0xFF8A1F

static lv_obj_t *metal, *number, *unit, *gear, *clock_, *sign, *limit, *bar, *amount, *kind;
static uint16_t tones[64]; // the picture is gray: its green part selects one of these
static float tint[3] = {-1}, filled; // filled: pixels of the bar, to the left below 0

static void paint(uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    const uint16_t *const gray = (const uint16_t *)art(ART_chrome)->data;
    for (int y = top; y < bottom; y++) {
        const uint16_t *in = gray + y * SIZE;
        uint16_t *out = pixels + y * stride;
        for (int x = left; x < right; x++) out[x] = tones[in[x] >> 5 & 63];
    }
}

// The ring goes over to another color in a third of a second. Bright places stay white, as on metal.
static void show_tint(uint32_t color)
{
    bool same = true;
    for (int i = 0; i < 3; i++) {
        const float want = (color >> (16 - 8 * i) & 255) / 255.0f, was = tint[i];
        tint[i] = was < 0 || fabsf(want - was) < 0.02f ? want : was + (want - was) * 0.25f;
        same = same && tint[i] == was;
    }
    if (same) return;
    for (int k = 0; k < 64; k++) {
        const float light = k / 63.0f, white = LV_MAX(0, light - 0.72f) / 0.28f;
        float c[3];
        for (int i = 0; i < 3; i++) c[i] = LV_MIN(1, light * 1.25f) * tint[i] * (1 - white) + white;
        tones[k] = (int)(c[0] * 31 + 0.5f) << 11 | (int)(c[1] * 63 + 0.5f) << 5 | (int)(c[2] * 31 + 0.5f);
    }
    lv_obj_invalidate(metal);
}

static void part(lv_layer_t *layer, int from, int to, lv_color_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = color, d.bg_opa = LV_OPA_COVER, d.radius = BAR_HIGH / 2;
    const lv_area_t a = {from, BAR_Y - BAR_HIGH / 2, to, BAR_Y + BAR_HIGH / 2 - 1};
    lv_draw_rect(layer, &d, &a);
}

static void draw_bar(lv_layer_t *layer)
{
    part(layer, MID - BAR_HALF, MID + BAR_HALF, HEX(0x20242D));
    const int end = lroundf(filled);
    if (end > 3) part(layer, MID - 4, MID + 4 + end, HEX(ORANGE));
    if (end < -3) part(layer, MID - 4 + end, MID + 4, HEX(GREEN));
    ui_line(layer, MID, BAR_Y - 14, MID, BAR_Y + 13, 3, lv_color_white()); // no boost and no vacuum
}

static void create(lv_obj_t *scr)
{
    metal = ui_pixels(scr, paint);
    clock_ = ui_text(scr, MID, 88, 120, &race_20, HEX(0xB9C3DE), "");
    gear = ui_text(scr, 148, 136, 70, &race_32, lv_color_white(), "");
    sign = ui_box(scr, 292, 112, 52, 48, 10, lv_color_white());
    limit = ui_text(sign, 26, 24, 50, &race_20, lv_color_black(), "");
    number = ui_text(scr, MID, 224, 300, &inter_136, lv_color_white(), "");
    unit = ui_text(scr, MID, 298, 100, &inter_17, HEX(0x8D97AD), "");
    bar = ui_canvas(scr, draw_bar);
    lv_obj_set_pos(bar, MID - BAR_HALF - 1, BAR_Y - 16);
    lv_obj_set_size(bar, 2 * BAR_HALF + 3, 32);
    amount = ui_text(scr, MID, 364, 160, &race_20, lv_color_white(), "");
    kind = ui_text(scr, MID, 388, 100, &inter_17, HEX(0x8D97AD), "");
}

static void update(const gauge_data_t *d)
{
    char s[24] = "";
    const float speed = d->v[CH_SPEED], boost = d->v[CH_BOOST];
    const int over = ui_over(d);
    show_tint(over ? RED : speed > 10 && boost < -BRAKES ? GREEN : SILVER);
    ui_set_channel(number, d, CH_SPEED);
    ui_set_color(number, LV_PART_MAIN, LV_STYLE_TEXT_COLOR, over ? HEX(0xFF5A4E) : lv_color_white());
    ui_set_text(unit, ui_unit(CH_SPEED));
    if (d->hour >= 0) snprintf(s, sizeof s, "%d:%02d", d->hour, d->minute);
    ui_set_text(clock_, s);
    ui_set_number(gear, d->v[CH_GEAR], "%.0f");
    lv_obj_set_flag(sign, LV_OBJ_FLAG_HIDDEN, d->limit <= 0);
    snprintf(s, sizeof s, "%d", ui_limit(d->limit));
    ui_set_text(limit, s);

    const float want = isnan(boost) ? 0 : LV_CLAMP(-1, boost > 0 ? boost / BOOST_MOST : boost / VACUUM_MOST, 1) * (BAR_HALF - 4), next = ui_ease(filled, want);
    if (next != filled) filled = next, lv_obj_invalidate(bar);
    if (isnan(boost)) snprintf(s, sizeof s, "--");
    else snprintf(s, sizeof s, ui_us() ? "%.1f %s" : "%.0f %s", fabsf(ui_value(d, CH_BOOST)), ui_unit(CH_BOOST));
    ui_set_text(amount, s);
    ui_set_text(kind, boost > 0 ? "boost" : "vacuum");
}

const face_t face_chrome = {BIT_OF(CH_SPEED) | BIT_OF(CH_BOOST) | BIT_OF(CH_GEAR), false, create, update, {ART_chrome}};
