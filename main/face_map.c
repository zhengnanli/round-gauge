// The map around the car, with the next turn from the phone. map.c draws the map itself.
#include <string.h>
#include "face.h"
#include "slide.h"
#include "map.h"
#include "raster.h"
#include <stdlib.h>

#define PANEL HEX(0x0A0F1A)

static lv_obj_t *picture, *hint, *speed_box, *speed, *unit, *card, *arrow, *distance, *street, *arrival_box, *arrival, *road_box, *road;
static uint8_t arrow_pixels[MAP_ICON * MAP_ICON];
static const lv_image_dsc_t arrow_image = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = MAP_ICON, .h = MAP_ICON, .stride = MAP_ICON},
    .data_size = sizeof arrow_pixels, .data = arrow_pixels};
static bool have_position;
static lv_obj_t *sign, *sign_text, *lanes, *lane_box;
static int limit, lane_count;
static uint8_t lane[MAP_LANES_MOST];

#define SPEED_Y 20
#define LANE_WIDTH 32
#define LANE_Y 411 // the middle
static lv_obj_t *exit_tab, *exit_text;
static bool leaving; // the next turn is an exit
static float gps_speed = NAN;

static lv_obj_t *panel(lv_obj_t *scr, int x, int y, int w, int h, int radius)
{
    lv_obj_t *p = ui_box(scr, x, y, w, h, radius, PANEL);
    lv_obj_set_style_bg_opa(p, LV_OPA_80, 0);
    return p;
}

#define SIGN_WIDTH 80 // three digits
#define SIGN_GAP 8

static lv_obj_t *white_sign(lv_obj_t *scr, int x) // texts are measured from inside its border
{
    lv_obj_t *p = ui_box(scr, x, SPEED_Y, SIGN_WIDTH, 62, 12, lv_color_white());
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_set_style_border_color(p, lv_color_black(), 0);
    return p;
}

static lv_obj_t *one_line(lv_obj_t *p, int x, int cy, int w, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = ui_text(p, x + w / 2, cy, w, font, color, "");
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    return l;
}

static void stroke(lv_layer_t *layer, float x0, float y0, float x1, float y1, lv_color_t color)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color, d.width = 5, d.round_start = d.round_end = 1;
    d.p1.x = lroundf(x0), d.p1.y = lroundf(y0), d.p2.x = lroundf(x1), d.p2.y = lroundf(y1);
    lv_draw_line(layer, &d);
}

static void head(lv_layer_t *layer, float x, float y, float dx, float dy, lv_color_t color)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = color;
    t.p[0] = (lv_point_precise_t){lroundf(x), lroundf(y)};
    t.p[1] = (lv_point_precise_t){lroundf(x - dx * 10 - dy * 7), lroundf(y - dy * 10 + dx * 7)};
    t.p[2] = (lv_point_precise_t){lroundf(x - dx * 10 + dy * 7), lroundf(y - dy * 10 - dx * 7)};
    lv_draw_triangle(layer, &t);
}

// The arrows of the lanes, as they are painted on the road; those of the route are bright. LaneView.java of the app has the same.
static void draw_lanes(lv_layer_t *layer)
{
    static const struct { int way; float dx, dy; } arrows[] = {{LANE_LEFT, -1, 0}, {LANE_HALF_LEFT, -0.71f, -0.71f}, {LANE_HALF_RIGHT, 0.71f, -0.71f}, {LANE_RIGHT, 1, 0}};
    for (int i = 0; i < lane_count; i++) {
        const int all = lane[i], left = all & (LANE_LEFT | LANE_HALF_LEFT), right = all & (LANE_RIGHT | LANE_HALF_RIGHT);
        const lv_color_t color = all & LANE_GOOD ? lv_color_white() : HEX(0x5B6478);
        const float y = LANE_Y, x = MID + (i - (lane_count - 1) / 2.0f) * LANE_WIDTH + (left && !right ? 4 : right && !left ? -4 : 0);
        if (all & LANE_BACK && !(all & ~(LANE_BACK | LANE_GOOD))) {
            stroke(layer, x + 6, y + 15, x + 6, y - 9, color);
            stroke(layer, x + 6, y - 9, x - 6, y - 9, color);
            stroke(layer, x - 6, y - 9, x - 6, y + 2, color);
            head(layer, x - 6, y + 11, 0, 1, color);
            continue;
        }
        const bool ahead = all & LANE_AHEAD;
        const bool half = all & (LANE_HALF_LEFT | LANE_HALF_RIGHT);
        const float bend = ahead && half ? y + 10 : ahead || half || (left && right) ? y + 4 : y - 4; // where the side arrows leave
        stroke(layer, x, y + 15, x, ahead ? y - 7 : bend, color);
        if (ahead) head(layer, x, y - 16, 0, -1, color);
        for (int k = 0; k < 4; k++) {
            if (!(all & arrows[k].way)) continue;
            const float dx = arrows[k].dx, dy = arrows[k].dy, from = bend;
            stroke(layer, x, from, x + dx * 8, from + dy * 8, color);
            head(layer, x + dx * 17, from + dy * 17, dx, dy, color);
        }
    }
}

static int style;

int gauge_ui_map_style(void) { return style; }

void gauge_ui_set_map_style(int s)
{
    if (s < 0 || s >= MAP_STYLES) return;
    if (s == MAP_PHONE && !map_colors()->set) s = MAP_NIGHT;
    style = s;
    map_set_style(s);
    app_map_style_changed(s);
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    if (slide_active()) return; // the end of a swipe
    gauge_ui_set_map_style((style + 1) % MAP_PHONE);
}

// The map goes straight into the memory that LVGL draws in, which is fast; a picture of its own would be in the slow one.
static void on_picture(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_COVER_CHECK) {
        lv_event_set_cover_res(e, LV_COVER_RES_COVER); // nothing below it has to be drawn
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    while (layer->draw_task_head) { // what is below must not come later
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    const lv_area_t *c = &layer->_clip_area, *b = &layer->buf_area;
    const lv_area_t a = {LV_MAX(c->x1, b->x1), LV_MAX(c->y1, b->y1), LV_MIN(c->x2, b->x2), LV_MIN(c->y2, b->y2)};
    if (a.x1 > a.x2 || a.y1 > a.y2) return;
    const int stride = layer->draw_buf->header.stride / 2;
    uint16_t *zero = (uint16_t *)layer->draw_buf->data - layer->buf_area.y1 * stride - layer->buf_area.x1;
    app_map_paint(zero, stride, a.x1, a.x2 + 1, a.y1, a.y2 + 1);
}

// The signs are on a display of their own in memory, where LVGL draws only what changes: that is once a second or so.
// Drawing them again for each picture of the map would take as long as the map.
static layer_t signs;

static void map_differs(bool in_signs) { if (!app_map_direct(in_signs)) lv_obj_invalidate(picture); }

static void signs_ready(lv_display_t *d, const lv_area_t *a, uint8_t *pixels)
{
    (void)pixels;
    raster_layer_rows(&signs, a->y1, a->y2 + 1);
    map_differs(true);
    lv_display_flush_ready(d);
}

static lv_obj_t *create_signs(void)
{
    const size_t size = MAP_SIZE * MAP_SIZE * sizeof(uint32_t);
    void *pixels = lv_malloc_zeroed(size + LV_DRAW_BUF_ALIGN);
    lv_display_t *d = lv_display_create(MAP_SIZE, MAP_SIZE);
    if (!pixels || !d) abort();
    pixels = lv_draw_buf_align(pixels, LV_COLOR_FORMAT_ARGB8888);
    signs.pixels = pixels;
    signs.colors = lv_malloc(MAP_SIZE * MAP_SIZE * sizeof *signs.colors);
    if (!signs.colors) abort();
    lv_display_set_color_format(d, LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_buffers(d, pixels, NULL, size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, signs_ready);
    lv_obj_t *scr = lv_display_get_screen_active(d);
    lv_obj_set_style_bg_opa(scr, LV_OPA_TRANSP, 0);
    map_set_signs(&signs);
    return scr;
}

static void create(lv_obj_t *scr)
{
    lv_obj_add_event_cb(scr, on_tap, LV_EVENT_SHORT_CLICKED, NULL);
    picture = ui_box(scr, 0, 0, MAP_SIZE, MAP_SIZE, 0, lv_color_black());
    lv_obj_set_style_bg_opa(picture, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(picture, on_picture, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(picture, on_picture, LV_EVENT_COVER_CHECK, NULL);
    scr = create_signs();
    hint = ui_text(scr, MID, MID, 320, &inter_17, HEX(0xB9C3DE), "Open Round Gauge\non your phone");

    // The speed and the limit are two signs of the same size
    speed_box = white_sign(scr, MID - SIGN_WIDTH / 2);
    speed = ui_text(speed_box, SIGN_WIDTH / 2 - 2, 22, SIGN_WIDTH, &inter_34, lv_color_black(), "");
    unit = ui_text(speed_box, SIGN_WIDTH / 2 - 2, 47, SIGN_WIDTH, &inter_17, lv_color_black(), "");

    // Like a highway sign, to stand out from the map in all colors. The glass is round: lower down its corners would be cut.
    card = ui_box(scr, 76, 310, 314, 80, 26, HEX(0x006B3F));
    lv_obj_set_style_border_width(card, 3, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    arrow = lv_image_create(card);
    lv_image_set_src(arrow, &arrow_image);
    lv_obj_set_pos(arrow, 11, 5);
    lv_obj_set_style_image_recolor(arrow, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(arrow, LV_OPA_COVER, 0);
    // As above the sign of an exit on a highway, on the side where it leaves
    exit_tab = ui_box(scr, MID + 28, 274, 126, 38, 10, HEX(0xFFC72C));
    lv_obj_set_style_border_width(exit_tab, 2, 0);
    lv_obj_set_style_border_color(exit_tab, lv_color_black(), 0);
    exit_text = ui_text(exit_tab, 61, 17, 122, &race_20, lv_color_black(), "");
    distance = one_line(card, 86, 24, 210, &race_32, lv_color_white());
    street = one_line(card, 86, 55, 210, &inter_17, lv_color_white());
    arrival_box = panel(scr, MID - 108, 396, 216, 30, 15);
    arrival = ui_text(arrival_box, 108, 15, 206, &inter_17, HEX(0xD5DCEC), "");

    lane_box = panel(scr, MID - 130, LANE_Y - 20, 260, 40, 20);
    lanes = ui_canvas(scr, draw_lanes);

    sign = white_sign(scr, MID + SIGN_GAP / 2);
    sign_text = ui_text(sign, SIGN_WIDTH / 2 - 2, 22, SIGN_WIDTH, &inter_34, lv_color_black(), "");
    ui_text(sign, SIGN_WIDTH / 2 - 2, 47, SIGN_WIDTH, &inter_17, lv_color_black(), "limit");

    road_box = panel(scr, MID - 110, 384, 220, 34, 17);
    road = ui_text(road_box, 110, 17, 200, &inter_17, lv_color_white(), "");
    lv_label_set_long_mode(road, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(road, lv_font_get_line_height(&inter_17));
}

static void show(lv_obj_t *o, bool yes)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == yes) lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !yes);
}

void face_map_show(map_frame_t frame, const map_info_t *info)
{
    static unsigned arrow_version;
    const bool route = info->turn_meters >= 0;
    have_position = frame != MAP_NOTHING;
    gps_speed = have_position ? info->speed : NAN;
    if (frame == MAP_NEW) map_differs(false);
    if (arrow_version != info->arrow_version) {
        arrow_version = info->arrow_version;
        memcpy(arrow_pixels, info->arrow, sizeof arrow_pixels);
        lv_obj_invalidate(arrow);
    }
    show(speed_box, have_position);
    show(hint, !have_position && !route);
    show(card, route);
    // An exit has its arrow in black on yellow
    const bool leave = route && info->exit[0];
    show(exit_tab, leave && info->exit[0] != '-');
    if (leave != leaving) {
        leaving = leave;
        lv_obj_set_style_bg_color(arrow, HEX(0xFFC72C), 0);
        lv_obj_set_style_bg_opa(arrow, leave ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(arrow, 14, 0);
        lv_obj_set_style_image_recolor(arrow, leave ? lv_color_black() : lv_color_white(), 0);
    }
    if (leave) {
        char text[24];
        snprintf(text, sizeof text, "EXIT %s", info->exit);
        ui_set_text(exit_text, text);
    }
    show(arrival_box, route && !info->lane_count);
    show(lane_box, route && info->lane_count);
    show(lanes, route && info->lane_count);
    if (lane_count != info->lane_count || memcmp(lane, info->lanes, sizeof lane)) {
        lane_count = info->lane_count;
        memcpy(lane, info->lanes, sizeof lane);
        lv_obj_invalidate(lanes);
    }
    limit = have_position ? info->limit : 0;
    show(sign, limit > 0);
    const int left = limit > 0 ? MID - SIGN_GAP / 2 - SIGN_WIDTH : MID - SIGN_WIDTH / 2; // the two together are in the middle
    if (lv_obj_get_style_x(speed_box, 0) != left) lv_obj_set_x(speed_box, left);
    show(road_box, !route && have_position && info->road[0]);
    ui_set_text(distance, info->distance);
    ui_set_text(street, info->street);
    ui_set_text(arrival, info->arrival);
    ui_set_text(road, info->road);
}

static void update(const gauge_data_t *d)
{
    // The car's own speed when it is there, else the phone's.
    gauge_data_t now = *d;
    if (d->link != LINK_LIVE || isnan(d->v[CH_SPEED])) now.v[CH_SPEED] = gps_speed;
    ui_set_channel(speed, &now, CH_SPEED);
    ui_set_text(unit, ui_unit(CH_SPEED));
    char text[8];
    // The signs have steps of 5; km/h came from mph for the most part
    snprintf(text, sizeof text, "%d", ui_us() ? (int)lroundf(limit / 1.609344f / 5) * 5 : limit);
    ui_set_text(sign_text, text);
    const bool fast = limit > 0 && now.v[CH_SPEED] > limit + 3; // 2 mph
    ui_set_color(speed_box, LV_PART_MAIN, LV_STYLE_BG_COLOR, fast ? HEX(0xD32F3A) : lv_color_white());
    ui_set_color(speed, LV_PART_MAIN, LV_STYLE_TEXT_COLOR, fast ? lv_color_white() : lv_color_black());
    ui_set_color(unit, LV_PART_MAIN, LV_STYLE_TEXT_COLOR, fast ? lv_color_white() : lv_color_black());
}

const face_t face_map = {BIT_OF(CH_SPEED), true, create, update, {ART_NONE}};
