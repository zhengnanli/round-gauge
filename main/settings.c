// Settings and Bluetooth pages. Swipe down or hold on a face to open them.
#include <string.h>
#include "face.h"

#define ROWS 12
#define ROW_H 50
#define PANEL HEX(0x141A30)
#define EDGE HEX(0x3A4670)
#define ACCENT HEX(0xF08A3C)
#define SOFT HEX(0xB9C3DE)
#define GREEN HEX(0x46D36B)

static lv_obj_t *settings, *bluetooth;
static lv_obj_t *unit_buttons[2], *rotation_buttons[ROTATION_AUTO + 1], *adapter_name, *adapter_state, *slider, *slider_text;
static lv_obj_t *state_line, *list, *hint, *scan_text;
static struct { lv_obj_t *button, *name, *tag, *bars[4]; device_t device; } rows[ROWS];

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
    if (lv_screen_active() == bluetooth) on_back(NULL);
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
    lv_obj_t *b = button(settings, 72, 278, 322, 70, on_open, (void *)PAGE_BLUETOOTH);
    adapter_name = left_text(b, 24, 24, 250, lv_color_white());
    adapter_state = left_text(b, 24, 48, 250, SOFT);
    ui_text(b, 296, 36, 30, &race_32, ACCENT, ">");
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
}

lv_obj_t *settings_screen(page_t p) { return p == PAGE_BLUETOOTH ? bluetooth : settings; }

void settings_opened(page_t p)
{
    if (p == PAGE_BLUETOOTH) lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
}

void settings_update(const gauge_data_t *d)
{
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
    ui_set_text(adapter_name, have ? paired.name : "IOS-Vlink (automatic)");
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
