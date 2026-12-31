// Settings, Bluetooth and Phones pages, and the question about a new phone. Swipe down or hold on a face to open the settings.
#include <string.h>
#include "face.h"

#define ROWS 12
#define ROW_H 50
#define PANEL HEX(0x141A30)
#define EDGE HEX(0x3A4670)
#define ACCENT HEX(0xF08A3C)
#define SOFT HEX(0xB9C3DE)
#define GREEN HEX(0x46D36B)
#define RED HEX(0xFF5A5A)
#define SURE_MS 4000 // for the second tap that unpairs a phone

static lv_obj_t *settings, *bluetooth, *phones;
static lv_obj_t *unit_buttons[2], *rotation_buttons[ROTATION_AUTO + 1], *adapter_state, *phone_state, *slider, *slider_text;
static lv_obj_t *state_line, *list, *hint, *scan_text;
static struct { lv_obj_t *button, *name, *tag, *bars[4]; device_t device; } rows[ROWS];
static lv_obj_t *phones_line, *phones_hint, *prompt, *prompt_name;
static struct { lv_obj_t *button, *name, *tag; } phone_rows[PHONES_MOST];
static int sure = -1; // this phone was tapped once
static uint32_t sure_since;

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = ui_box(parent, x, y, w, h, 18, PANEL);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(b, LV_OPA_90, 0);
    lv_obj_set_style_bg_color(b, EDGE, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_color(b, EDGE, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, arg);
    return b;
}

static void on_units(lv_event_t *e) { gauge_ui_set_units(lv_event_get_user_data(e) != NULL); }
static void on_rotation(lv_event_t *e) { gauge_ui_set_rotation((intptr_t)lv_event_get_user_data(e)); }
static void on_slider(lv_event_t *e) { (void)e; gauge_ui_set_brightness(lv_slider_get_value(slider)); }
static void on_open(lv_event_t *e) { gauge_ui_open((page_t)(intptr_t)lv_event_get_user_data(e)); }
static void on_scan(lv_event_t *e) { (void)e; app_scan(!app_scanning()); }
static void on_forget(lv_event_t *e) { (void)e; app_forget(); }

static void on_row(lv_event_t *e)
{
    app_pair(&rows[(intptr_t)lv_event_get_user_data(e)].device);
}

static void on_phone(lv_event_t *e)
{
    const int i = (intptr_t)lv_event_get_user_data(e);
    const bool again = sure == i;
    sure = again ? -1 : i, sure_since = lv_tick_get();
    if (again) app_phone_unpair(i);
}

static void on_answer(lv_event_t *e)
{
    app_phone_answer(lv_event_get_user_data(e) != NULL);
    lv_obj_add_flag(prompt, LV_OBJ_FLAG_HIDDEN);
}

static void on_back(lv_event_t *e)
{
    (void)e;
    app_scan(false);
    gauge_ui_open(PAGE_SETTINGS);
}

static void on_gesture(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_TOP) return;
    lv_indev_wait_release(lv_indev_active());
    if (lv_screen_active() != settings) on_back(NULL);
    else gauge_ui_open(PAGE_FACES);
}

static lv_obj_t *page(const char *title, int title_y)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s, on_gesture, LV_EVENT_GESTURE, NULL);
    ui_picture(s, ART_city);
    ui_text(s, MID, title_y, 220, &race_20, lv_color_white(), title);
    return s;
}

static lv_obj_t *left_text(lv_obj_t *p, int x, int cy, int w, lv_color_t color)
{
    lv_obj_t *l = ui_text(p, x + w / 2, cy, w, &inter_17, color, "");
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(&inter_17));
    return l;
}

void settings_create(void)
{
    settings = page("SETTINGS", 32);
    for (int us = 0; us < 2; us++) {
        lv_obj_t *b = unit_buttons[us] = button(settings, us ? 236 : 84, 50, 146, 58, on_units, us ? settings : NULL);
        ui_text(b, 73, 19, 140, &inter_17, lv_color_white(), us ? "American" : "International");
        ui_text(b, 73, 40, 140, &inter_17, SOFT, us ? "mph °F psi" : "km/h °C kPa");
    }
    ui_text(settings, MID, 124, 200, &inter_17, SOFT, "Rotation");
    for (int i = 0; i <= ROTATION_AUTO; i++) {
        static const char *const names[] = {"0°", "90°", "180°", "270°", "Auto"};
        lv_obj_t *b = rotation_buttons[i] = button(settings, 56 + i * 72, 138, 66, 46, on_rotation, (void *)(intptr_t)i);
        ui_text(b, 33, 23, 62, &inter_17, lv_color_white(), names[i]);
    }
    slider_text = ui_text(settings, MID, 202, 200, &inter_17, SOFT, "");
    slider = lv_slider_create(settings);
    lv_obj_set_pos(slider, 72, 220);
    lv_obj_set_size(slider, 322, 22);
    lv_obj_set_ext_click_area(slider, 12);
    lv_obj_remove_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE); // a slanted drag must not close the page
    lv_slider_set_range(slider, BRIGHTNESS_MIN, 100);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, EDGE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_add_event_cb(slider, on_slider, LV_EVENT_VALUE_CHANGED, NULL);
    ui_text(settings, MID, 264, 200, &inter_17, SOFT, "Bluetooth");
    lv_obj_t *b;
    for (int i = 0; i < 2; i++) {
        b = button(settings, i ? 237 : 68, 278, 161, 70, on_open, (void *)(intptr_t)(i ? PAGE_PHONES : PAGE_BLUETOOTH));
        lv_label_set_text(left_text(b, 16, 24, 110, lv_color_white()), i ? "Phone" : "Adapter");
        *(i ? &phone_state : &adapter_state) = left_text(b, 16, 48, 134, SOFT);
        ui_text(b, 142, 24, 24, &race_20, ACCENT, ">");
    }
    b = button(settings, MID - 70, 360, 140, 50, on_open, (void *)PAGE_FACES);
    ui_text(b, 70, 25, 120, &inter_17, lv_color_white(), "Done");

    bluetooth = page("BLUETOOTH", 36);
    state_line = ui_text(bluetooth, MID, 64, 290, &inter_17, SOFT, "");
    list = ui_box(bluetooth, 53, 84, 360, 246, 0, PANEL);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    for (int i = 0; i < ROWS; i++) {
        b = rows[i].button = button(list, 0, i * (ROW_H + 6), 360, ROW_H, on_row, (void *)(intptr_t)i);
        rows[i].name = left_text(b, 20, ROW_H / 2, 200, lv_color_white());
        rows[i].tag = ui_text(b, 270, ROW_H / 2, 84, &inter_17, GREEN, "");
        for (int k = 0; k < 4; k++) rows[i].bars[k] = ui_box(b, 318 + k * 7, 28 - k * 4, 5, 8 + k * 4, 1, EDGE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
    hint = ui_text(bluetooth, MID, 200, 300, &inter_17, SOFT, "");
    b = button(bluetooth, 104, 340, 124, 48, on_scan, NULL);
    scan_text = ui_text(b, 62, 24, 110, &inter_17, lv_color_white(), "");
    b = button(bluetooth, 238, 340, 124, 48, on_forget, NULL);
    ui_text(b, 62, 24, 110, &inter_17, lv_color_white(), "Forget");
    b = button(bluetooth, MID - 56, 396, 112, 44, on_back, NULL);
    ui_text(b, 56, 22, 100, &inter_17, lv_color_white(), "Back");

    phones = page("PHONES", 50);
    phones_line = ui_text(phones, MID, 82, 320, &inter_17, SOFT, "");
    for (int i = 0; i < PHONES_MOST; i++) {
        b = phone_rows[i].button = button(phones, 53, 108 + i * (ROW_H + 8), 360, ROW_H, on_phone, (void *)(intptr_t)i);
        phone_rows[i].name = left_text(b, 20, ROW_H / 2, 230, lv_color_white());
        phone_rows[i].tag = ui_text(b, 300, ROW_H / 2, 100, &inter_17, ACCENT, "");
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    }
    phones_hint = ui_text(phones, MID, 200, 340, &inter_17, SOFT, "No phone is paired");
    b = button(phones, MID - 70, 360, 140, 50, on_back, NULL);
    ui_text(b, 70, 25, 120, &inter_17, lv_color_white(), "Back");
}

void settings_prompt_create(void)
{
    prompt = ui_box(lv_layer_top(), 0, 0, SIZE, SIZE, 0, lv_color_black());
    lv_obj_set_style_bg_opa(prompt, LV_OPA_70, 0);
    lv_obj_add_flag(prompt, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE); // no touch goes to the face
    lv_obj_t *box = ui_box(prompt, MID - 165, 128, 330, 210, 28, PANEL);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, ACCENT, 0);
    ui_text(box, 165, 38, 300, &race_20, lv_color_white(), "Pair this phone?");
    prompt_name = ui_text(box, 165, 84, 300, &race_32, ACCENT, "");
    lv_label_set_long_mode(prompt_name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(prompt_name, lv_font_get_line_height(&race_32));
    for (int yes = 0; yes < 2; yes++) {
        lv_obj_t *b = button(box, yes ? 172 : 20, 130, 138, 60, on_answer, yes ? box : NULL);
        if (yes) lv_obj_set_style_border_color(b, GREEN, 0);
        ui_text(b, 69, 30, 120, &race_20, lv_color_white(), yes ? "Pair" : "No");
    }
}

bool settings_prompt(void)
{
    pairing_t p;
    app_phones(&p);
    const bool was = !lv_obj_has_flag(prompt, LV_OBJ_FLAG_HIDDEN);
    if (p.asking) ui_set_text(prompt_name, p.guest.name);
    if (p.asking != was) lv_obj_set_flag(prompt, LV_OBJ_FLAG_HIDDEN, !p.asking);
    return p.asking && !was;
}

lv_obj_t *settings_screen(page_t p) { return p == PAGE_BLUETOOTH ? bluetooth : p == PAGE_PHONES ? phones : settings; }

void settings_opened(page_t p)
{
    if (p == PAGE_BLUETOOTH) lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    sure = -1;
}

static void phones_update(void)
{
    pairing_t p;
    app_phones(&p);
    const phones_t *all = &p.phones;
    const bool here = pairing_allowed(&p);
    ui_set_text(phone_state, here ? "Connected" : all->count ? "Paired" : "Not paired");
    lv_obj_set_style_text_color(phone_state, here ? GREEN : SOFT, 0);
    ui_set_text(phones_line, all->count == PHONES_MOST ? "Four phones at most" : "To add one: \"Pair\" in its app");
    lv_obj_set_flag(phones_hint, LV_OBJ_FLAG_HIDDEN, all->count > 0);
    if (sure >= 0 && lv_tick_elaps(sure_since) > SURE_MS) sure = -1;
    for (int i = 0; i < PHONES_MOST; i++) {
        lv_obj_set_flag(phone_rows[i].button, LV_OBJ_FLAG_HIDDEN, i >= all->count);
        if (i >= all->count) continue;
        ui_set_text(phone_rows[i].name, all->list[i].name);
        ui_set_color(phone_rows[i].name, 0, LV_STYLE_TEXT_COLOR, i == p.current ? GREEN : lv_color_white());
        ui_set_text(phone_rows[i].tag, i == sure ? "Tap again" : "Unpair");
        ui_set_color(phone_rows[i].tag, 0, LV_STYLE_TEXT_COLOR, i == sure ? RED : ACCENT);
    }
}

void settings_update(const gauge_data_t *d)
{
    phones_update();
    static const char *const states[] = {"Looking for it", "Connecting", "Not an OBD adapter", "Connected, car is off", "Connected"};
    device_t paired;
    bool have = app_paired(&paired);
    const char *state = app_scanning() ? "Scanning" : states[d->link];
    for (int us = 0; us < 2; us++)
        lv_obj_set_style_border_color(unit_buttons[us], us == ui_us() ? ACCENT : EDGE, 0);
    for (int i = 0; i <= ROTATION_AUTO; i++)
        lv_obj_set_style_border_color(rotation_buttons[i], i == gauge_ui_rotation() ? ACCENT : EDGE, 0);
    char percent[24];
    snprintf(percent, sizeof percent, "Brightness %d%%", gauge_ui_brightness());
    ui_set_text(slider_text, percent);
    if (!lv_slider_is_dragged(slider)) lv_slider_set_value(slider, gauge_ui_brightness(), LV_ANIM_OFF);
    ui_set_text(adapter_state, state);
    lv_obj_set_style_text_color(adapter_state, d->link == LINK_LIVE ? GREEN : SOFT, 0);

    char line[64];
    if (app_scanning()) snprintf(line, sizeof line, "Tap your adapter");
    else snprintf(line, sizeof line, "%s: %s", have ? paired.name : "Automatic", state);
    ui_set_text(state_line, line);
    ui_set_text(scan_text, app_scanning() ? "Stop" : "Scan");

    device_t found[ROWS];
    int n = app_devices(found, ROWS);
    ui_set_text(hint, n ? "" : app_scanning() ? "Scanning ..." : "Tap Scan to find adapters");
    for (int i = 0; i < ROWS; i++) {
        lv_obj_set_flag(rows[i].button, LV_OBJ_FLAG_HIDDEN, i >= n);
        if (i >= n) continue;
        rows[i].device = found[i];
        bool mine = have && memcmp(found[i].addr, paired.addr, sizeof paired.addr) == 0;
        ui_set_text(rows[i].name, found[i].name);
        ui_set_text(rows[i].tag, mine ? "Paired" : found[i].obd ? "OBD" : "");
        lv_obj_set_style_text_color(rows[i].tag, mine ? GREEN : ACCENT, 0);
        for (int k = 0; k < 4; k++)
            lv_obj_set_style_bg_color(rows[i].bars[k], found[i].rssi > -92 + k * 10 ? lv_color_white() : EDGE, 0);
    }
}
