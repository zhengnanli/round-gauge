// Notes over the faces: arrival, the name of the area, music, calls, and warnings about the car.
#include "face.h"

// A warning comes when the value has been past the limit for some time, and once until the value is past `again`.
// All channels are read on all faces, those that the face does not show every few seconds (obd.c).
static const struct { note_t kind; channel_t ch; float limit, again; uint32_t ms; } warnings[] = { // the most important first
    {NOTE_HOT, CH_COOLANT, COOLANT_HOT, COOLANT_HOT - 10, 0},
    {NOTE_TIRE, CH_TIRE_FL, TIRE_LOW, TIRE_LOW + 10, 0},
    {NOTE_TIRE, CH_TIRE_FR, TIRE_LOW, TIRE_LOW + 10, 0},
    {NOTE_TIRE, CH_TIRE_RL, TIRE_LOW, TIRE_LOW + 10, 0},
    {NOTE_TIRE, CH_TIRE_RR, TIRE_LOW, TIRE_LOW + 10, 0},
    {NOTE_VOLTS, CH_VOLTS, 11.8f, 12.4f, 30000}, // the starter pulls it down for a moment
    {NOTE_FUEL, CH_FUEL, FUEL_LOW, 20, 0},
};
#define WARNINGS ((int)(sizeof warnings / sizeof warnings[0]))

// A note replaces those of a lower rank. Area and music also replace each other.
static const uint8_t ranks[] = {[NOTE_AREA] = 0, [NOTE_MUSIC] = 0, [NOTE_ARRIVED] = 1, [NOTE_FUEL] = 1, [NOTE_CALL] = 2,
                                [NOTE_VOLTS] = 3, [NOTE_TIRE] = 3, [NOTE_HOT] = 4};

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
    static const uint32_t rims[] = {0, 0xFFC24F, 0x40F4FF, 0xFF3FA4, 0x4ADE80, 0xF08A3C, 0xFF3B3B, 0xFF3B3B, 0xFF3B3B},
                          times[] = {0, 7000, 4000, 5000, 0, 20000, 20000, 20000, 0};
    if (kind < NOTE_ARRIVED || kind > NOTE_HOT) return;
    if (!title[0]) { // the call has ended
        if (showing == (int)kind) hide();
        return;
    }
    if (kind == NOTE_AREA && !gauge_ui_map_visible()) return;
    if (showing && showing != (int)kind && ranks[showing] && ranks[kind] <= ranks[showing]) return;
    hide();
    const bool wide = kind == NOTE_ARRIVED;
    ui_set_text(wide ? band_title : box_title, title);
    ui_set_text(wide ? band_detail : box_detail, detail);
    if (!wide) lv_obj_set_style_border_color(box, HEX(rims[kind]), 0);
    lv_obj_remove_flag(wide ? band : box, LV_OBJ_FLAG_HIDDEN);
    showing = kind, since = lv_tick_get(), lasts = times[kind];
}

static void warn(const gauge_data_t *d, note_t kind, channel_t ch)
{
    static const char *const tires[] = {"Front left", "Front right", "Rear left", "Rear right"};
    char title[40], detail[40] = "";
    const float v = ui_value(d, ch);
    switch (kind) {
    case NOTE_HOT:
        snprintf(title, sizeof title, "Engine hot: %.0f %s", v, ui_unit(ch));
        snprintf(detail, sizeof detail, "Stop when it is safe");
        break;
    case NOTE_TIRE:
        snprintf(title, sizeof title, "Low tire: %.*f %s", ui_us(), v, ui_unit(ch));
        snprintf(detail, sizeof detail, "%s", tires[ch - CH_TIRE_FL]);
        break;
    case NOTE_VOLTS:
        snprintf(title, sizeof title, "Low battery: %.1f V", v);
        snprintf(detail, sizeof detail, "It may not be charging");
        break;
    default:
        snprintf(title, sizeof title, "Low fuel: %.0f%%", v);
        snprintf(detail, sizeof detail, "Tap for the nearest gas station");
    }
    gauge_ui_note(kind, title, detail);
}

void notes_update(const gauge_data_t *d)
{
    static bool told[WARNINGS], past[WARNINGS];
    static uint32_t past_since[WARNINGS];
    if (showing && lasts && lv_tick_elaps(since) > lasts) hide();
    for (int i = 0; i < WARNINGS; i++) {
        const note_t kind = warnings[i].kind;
        const channel_t ch = warnings[i].ch;
        const float v = d->link == LINK_LIVE ? d->v[ch] : NAN, limit = warnings[i].limit, again = warnings[i].again;
        const bool high = again < limit; // the limit is an upper one
        if (high ? v < again : v > again) told[i] = false;
        if (kind == NOTE_HOT && showing == NOTE_HOT) { // it stays until a tap, or until the engine is cooler
            if (d->link != LINK_LIVE || !told[i]) hide(), told[i] = false;
            else if (!isnan(v)) warn(d, kind, ch);
            continue;
        }
        const bool was = past[i];
        past[i] = high ? v >= limit : v < limit;
        if (!past[i]) continue;
        if (!was) past_since[i] = lv_tick_get();
        if (told[i] || lv_tick_elaps(past_since[i]) < warnings[i].ms) continue;
        if (showing && ranks[showing] && ranks[kind] <= ranks[showing]) continue; // later
        warn(d, kind, ch);
        told[i] = true;
    }
}
