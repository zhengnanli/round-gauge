// Notes over the faces: arrival, the name of the area, music, calls, and low fuel.
#include "face.h"

#define LOW_FUEL 12  // %
#define FUEL_AGAIN 20

static lv_obj_t *band, *band_title, *band_detail, *box, *box_title, *box_detail;
static uint32_t since, lasts; // lasts 0: until the next note
static int showing;           // note_t; 0: none

static void hide(void)
{
    lv_obj_add_flag(band, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    showing = 0;
}

static void on_tap(lv_event_t *e)
{
    (void)e;
    const int was = showing;
    hide();
    if (was == NOTE_FUEL) app_find_gas();
}

static lv_obj_t *line(lv_obj_t *p, int cx, int cy, int w, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = ui_text(p, cx, cy, w, font, HEX(color), "");
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    return l;
}

void notes_create(void)
{
    band = ui_box(lv_layer_top(), 0, 158, SIZE, 150, 0, lv_color_black());
    lv_obj_set_style_bg_opa(band, LV_OPA_80, 0);
    band_title = line(band, MID, 56, 420, &race_32, 0xFFC24F);
    band_detail = line(band, MID, 100, 400, &race_20, 0xFFFFFF);
    box = ui_box(lv_layer_top(), MID - 150, 96, 300, 64, 24, HEX(0x141A30));
    lv_obj_set_style_border_width(box, 2, 0);
    box_title = line(box, 150, 21, 270, &race_20, 0xFFFFFF);
    box_detail = line(box, 150, 45, 270, &inter_17, 0xB9C3DE);
    lv_obj_t *const both[] = {band, box};
    for (int i = 0; i < 2; i++) {
        lv_obj_add_flag(both[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(both[i], on_tap, LV_EVENT_SHORT_CLICKED, NULL);
    }
    hide();
}

void gauge_ui_note(note_t kind, const char *title, const char *detail)
{
    static const uint32_t rims[] = {0, 0xFFC24F, 0x40F4FF, 0xFF3FA4, 0x4ADE80, 0xF08A3C}, times[] = {0, 7000, 4000, 5000, 0, 20000};
    if (kind < NOTE_ARRIVED || kind > NOTE_FUEL) return;
    if (!title[0]) { // the call has ended
        if (showing == (int)kind) hide();
        return;
    }
    if (kind == NOTE_AREA && !gauge_ui_map_visible()) return;
    if (showing && kind != NOTE_CALL && (showing == NOTE_CALL || showing == NOTE_FUEL || showing == NOTE_ARRIVED)) return; // more important
    hide();
    const bool wide = kind == NOTE_ARRIVED;
    ui_set_text(wide ? band_title : box_title, title);
    ui_set_text(wide ? band_detail : box_detail, detail);
    if (!wide) lv_obj_set_style_border_color(box, HEX(rims[kind]), 0);
    lv_obj_remove_flag(wide ? band : box, LV_OBJ_FLAG_HIDDEN);
    showing = kind, since = lv_tick_get(), lasts = times[kind];
}

void notes_update(const gauge_data_t *d)
{
    static bool told;
    if (showing && lasts && lv_tick_elaps(since) > lasts) hide();
    const float fuel = d->link == LINK_LIVE ? d->v[CH_FUEL] : NAN;
    if (fuel > FUEL_AGAIN) told = false;
    if (told || !(fuel < LOW_FUEL)) return;
    told = true;
    char text[24];
    snprintf(text, sizeof text, "Low fuel: %.0f%%", fuel);
    gauge_ui_note(NOTE_FUEL, text, "Tap for the nearest gas station");
}
