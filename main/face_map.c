// The map around the car, with the next turn from the phone. main.c draws the map itself (map.c).
#include <string.h>
#include "face.h"
#include "slide.h"
#include "map.h"

#define PANEL HEX(0x0A0F1A)

static lv_obj_t *picture, *hint, *speed_box, *speed, *unit, *card, *arrow, *distance, *street, *arrival, *road_box, *road;
static lv_image_dsc_t map_image = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SIZE, .h = SIZE, .stride = SIZE * 2},
    .data_size = SIZE * SIZE * 2};
static uint8_t arrow_pixels[MAP_ICON * MAP_ICON];
static const lv_image_dsc_t arrow_image = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = MAP_ICON, .h = MAP_ICON, .stride = MAP_ICON},
    .data_size = sizeof arrow_pixels, .data = arrow_pixels};
static bool have_position;
static float gps_speed = NAN;

static lv_obj_t *panel(lv_obj_t *scr, int x, int y, int w, int h, int radius)
{
    lv_obj_t *p = ui_box(scr, x, y, w, h, radius, PANEL);
    lv_obj_set_style_bg_opa(p, LV_OPA_80, 0);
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

static int style;

void gauge_ui_set_map_style(int s)
{
    static const uint32_t accents[] = {0xFFB03A, 0xFF6AC8, 0xFFB03A};
    if (s < 0 || s >= MAP_STYLES) return;
    const map_colors_t *phone = map_colors();
    if (s == MAP_PHONE && !phone->set) s = MAP_NIGHT;
    const uint16_t ring = phone->colors[4];
    style = s;
    lv_obj_set_style_text_color(distance, s == MAP_PHONE ? lv_color_make(ring >> 11 << 3, (ring >> 5 & 63) << 2, (ring & 31) << 3) : HEX(accents[s]), 0);
    lv_obj_set_style_text_color(arrival, (s == MAP_PHONE ? phone->light : s == MAP_DAY) ? HEX(0x20242E) : HEX(0xD5DCEC), 0);
    map_set_style(s);
    app_map_style_changed(s);
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    if (slide_active()) return; // the end of a swipe
    gauge_ui_set_map_style((style + 1) % (map_colors()->set ? MAP_STYLES : MAP_PHONE));
}

static void create(lv_obj_t *scr)
{
    lv_obj_add_event_cb(scr, on_tap, LV_EVENT_SHORT_CLICKED, NULL);
    picture = lv_image_create(scr);
    hint = ui_text(scr, MID, MID, 320, &inter_17, HEX(0xB9C3DE), "Open Round Gauge\non your phone");

    speed_box = panel(scr, MID - 58, 20, 116, 62, 31);
    speed = ui_text(speed_box, 58, 24, 110, &inter_34, lv_color_white(), "");
    unit = ui_text(speed_box, 58, 49, 100, &inter_17, HEX(0xB9C3DE), "");

    card = panel(scr, 70, 332, 326, 84, 26);
    arrow = lv_image_create(card);
    lv_image_set_src(arrow, &arrow_image);
    lv_obj_set_pos(arrow, 14, 10);
    lv_obj_set_style_image_recolor(arrow, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(arrow, LV_OPA_COVER, 0);
    distance = one_line(card, 94, 28, 220, &race_32, lv_color_white());
    street = one_line(card, 94, 60, 220, &inter_17, lv_color_white());
    arrival = ui_text(scr, MID, 432, 200, &inter_17, HEX(0xD5DCEC), "");

    road_box = panel(scr, MID - 110, 384, 220, 34, 17);
    road = ui_text(road_box, 110, 17, 200, &inter_17, lv_color_white(), "");
    lv_label_set_long_mode(road, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(road, lv_font_get_line_height(&inter_17));
}

static void show(lv_obj_t *o, bool yes)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == yes) lv_obj_set_flag(o, LV_OBJ_FLAG_HIDDEN, !yes);
}

void face_map_show(const uint16_t *pixels, const map_info_t *info)
{
    static unsigned arrow_version;
    const bool route = info->turn_meters >= 0;
    have_position = pixels != NULL;
    gps_speed = have_position ? info->speed : NAN;
    if (pixels && map_image.data != (const uint8_t *)pixels) { // else the picture is the same
        map_image.data = (const uint8_t *)pixels;
        lv_image_set_src(picture, &map_image);
        lv_obj_invalidate(picture);
    }
    if (arrow_version != info->arrow_version) {
        arrow_version = info->arrow_version;
        memcpy(arrow_pixels, info->arrow, sizeof arrow_pixels);
        lv_obj_invalidate(arrow);
    }
    show(picture, have_position);
    show(speed_box, have_position);
    show(hint, !have_position && !route);
    show(card, route);
    show(arrival, route);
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
}

const face_t face_map = {BIT_OF(CH_SPEED), true, create, update, {ART_NONE}};
