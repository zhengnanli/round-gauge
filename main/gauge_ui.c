// Face switching, the shared link-state pill, and the LVGL helpers.
#include <stdlib.h>
#include <string.h>
#include "face.h"
#include "rotate.h"
#include "slide.h"
#include "src/draw/lv_draw_private.h"

static const face_t *const faces[] = {&face_sunset, &face_race, &face_comic_tach, &face_comic_grid,
                                      &face_comic_tires, &face_g, &face_overview, &face_clock, &face_map, &face_vice,
                                      &face_classic, &face_turbo, &face_hud, &face_pixel, &face_orbit, &face_shanshui, &face_sprint,
                                      &face_liquid, &face_chrome, &face_dial};
#define FACES ((int)(sizeof faces / sizeof faces[0]))

#define SWEEP_MS 220 // a little more than a slide takes

static lv_obj_t *screens[FACES];
static lv_obj_t *pill, *pill_text;
static lv_obj_t *toast, *toast_text, *counter, *counter_text, *cover; // cover: black, the screen is "off"
static uint32_t toast_since;
static int brightness = 100;
static volatile int current;
static page_t page;
static bool us_units;
static int rotation, quarters = -1;

static gauge_data_t latest;

static void load(const face_t *f)
{
    for (int i = 0; i < 2; i++) art_load(f->art[i]);
}

static int neighbor(bool left) { return (current + (left ? 1 : FACES - 1)) % FACES; }

// Get the pictures of the next faces while nobody swipes, so that a swipe starts at once.
static void prepare(void)
{
    static int seen = -1, done;
    static uint32_t since;
    if (page != PAGE_FACES) seen = -1; // the settings took a place, and need it until they are gone
    else if (seen != current) seen = current, done = 0, since = lv_tick_get();
    if (page != PAGE_FACES || done == 2 || lv_tick_elaps(since) < SWEEP_MS + 80) return;
    load(faces[current]); // so that it stays
    load(faces[neighbor(done++ == 0)]);
}

static void sweep_begin(bool left)
{
    int next = neighbor(left);
    load(faces[current]);
    load(faces[next]);
    faces[next]->update(&latest);
    slide_begin(screens[current], screens[next], left ? SLIDE_LEFT : SLIDE_RIGHT);
}

static void sweep(bool left)
{
    slide_stop();
    int next = neighbor(left);
    sweep_begin(left);
    current = next;
    slide_end(true);
}

// The picture follows the finger to the left and right. A short flick is enough to
// change the face; after a slow drag, the way counts.
#define DRAG_START 10
#define FLICK_MS 300
#define DRAG_ENOUGH 110

static void on_finger(lv_event_t *e)
{
    static lv_point_t start;
    static uint32_t since;
    static bool dragging, left;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    const int dx = p.x - start.x, dy = p.y - start.y;
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        slide_stop(); // a swipe during the slide of the last one
        start = p, since = lv_tick_get(), dragging = false;
        break;
    case LV_EVENT_PRESSING:
        if (!dragging && page == PAGE_FACES && LV_ABS(dx) >= DRAG_START && LV_ABS(dx) > LV_ABS(dy)) {
            dragging = true, left = dx < 0;
            sweep_begin(left);
        }
        if (dragging) slide_to(dx);
        break;
    default: { // released, or lost
        if (!dragging) break;
        dragging = false;
        const int way = left ? -dx : dx;
        const bool finish = way >= DRAG_ENOUGH || (way > 0 && lv_tick_elaps(since) < FLICK_MS);
        if (finish) current = neighbor(left);
        slide_end(finish);
    }
    }
}

static void follow_finger(lv_obj_t *screen)
{
    static const lv_event_code_t codes[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
    lv_obj_add_flag(screen, LV_OBJ_FLAG_PRESS_LOCK); // the touch stays with this screen when the slide replaces it
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(screen, on_finger, codes[i], NULL);
}

static void on_gesture(lv_event_t *e)
{
    (void)e;
    if (slide_active() || lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_BOTTOM) return;
    lv_indev_wait_release(lv_indev_active());
    gauge_ui_open(PAGE_SETTINGS);
}

static void on_hold(lv_event_t *e)
{
    (void)e;
    if (slide_active()) return;
    lv_indev_wait_release(lv_indev_active());
    gauge_ui_open(PAGE_SETTINGS);
}

static void turn(int q)
{
    if (q == quarters) return;
    quarters = q;
    rotate_set(q);
    app_turned(q);
}

void gauge_ui_set_rotation(int setting)
{
    if (setting < 0 || setting > ROTATION_AUTO) return;
    rotation = setting;
    if (setting != ROTATION_AUTO) turn(setting);
    app_rotation_changed(setting);
}

int gauge_ui_rotation(void) { return rotation; }

static void show_toast(const char *text)
{
    ui_set_text(toast_text, text);
    lv_obj_remove_flag(toast, LV_OBJ_FLAG_HIDDEN);
    toast_since = lv_tick_get();
}

// Black pixels of this panel give no light. A tap wakes it and does nothing else.
static void on_wake(lv_event_t *e)
{
    (void)e;
    lv_indev_wait_release(lv_indev_active());
    lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN);
}

void gauge_ui_set_brightness(int percent)
{
    brightness = LV_CLAMP(BRIGHTNESS_MIN, percent, 100);
    app_brightness_changed(brightness);
}

int gauge_ui_brightness(void) { return brightness; }

// The next darker step, and from the darkest back to full.
static void step_brightness(void)
{
    static const int steps[] = {60, 30, 10};
    int next = 100;
    for (int i = 2; i >= 0; i--)
        if (steps[i] < brightness) next = steps[i];
    gauge_ui_set_brightness(next);
    char text[24];
    snprintf(text, sizeof text, "Brightness %d%%", next);
    show_toast(text);
}

void gauge_ui_press(button_id_t button, press_t press)
{
    if (press == PRESS_NONE || (button == BUTTON_PWR && press == PRESS_LONG)) return; // the power chip's own
    if (!lv_obj_has_flag(cover, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN);
    } else if (button == BUTTON_PWR && press == PRESS_SINGLE) {
        lv_obj_remove_flag(cover, LV_OBJ_FLAG_HIDDEN);
    } else if (button == BUTTON_PWR) {
        step_brightness();
    } else if (press == PRESS_SINGLE) {
        app_scan(false); // the Bluetooth page may be open
        if (page != PAGE_FACES) gauge_ui_show(current);
        sweep(true);
    } else if (press == PRESS_DOUBLE) {
        gauge_ui_set_units(!us_units);
        show_toast(us_units ? "American units" : "International units");
    } else {
        app_reconnect();
        show_toast("Reconnecting");
    }
}

bool gauge_ui_next(void)
{
    if (page != PAGE_FACES || slide_active() || !lv_obj_has_flag(cover, LV_OBJ_FLAG_HIDDEN)) return false;
    sweep(true);
    return true;
}

void gauge_ui_count(int seconds)
{
    if (seconds) ui_set_number(counter_text, seconds, "%.0f");
    lv_obj_set_flag(counter, LV_OBJ_FLAG_HIDDEN, seconds == 0);
}

void gauge_ui_demo(bool on)
{
    static int before;
    if (on) before = current;
    else gauge_ui_note(NOTE_ARRIVED, "", ""); // of the demo
    app_scan(false); // the Bluetooth page may be open
    lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN);
    int map = 0;
    while (faces[map] != &face_map) map++;
    gauge_ui_show(on ? map : before);
    gauge_ui_count(0);
    if (!on) show_toast("End of the demo");
}

void gauge_ui_create(int face, bool us, int turned)
{
    us_units = us;
    for (int i = 0; i < FACES; i++) {
        lv_obj_t *s = screens[i] = lv_obj_create(NULL);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(s, lv_color_black(), 0);
        follow_finger(s);
        lv_obj_add_event_cb(s, on_gesture, LV_EVENT_GESTURE, NULL);
        lv_obj_add_event_cb(s, on_hold, LV_EVENT_LONG_PRESSED, NULL);
        faces[i]->create(s);
    }
    settings_create();
    follow_finger(slide_create());
    pill = ui_box(lv_layer_top(), MID - 62, 424, 124, 28, 14, HEX(0x3A1518));
    pill_text = ui_text(pill, 62, 14, 124, &inter_17, HEX(0xFFB4B4), "");
    notes_create();
    settings_prompt_create();
    toast = ui_box(lv_layer_top(), MID - 110, 204, 220, 58, 29, HEX(0x141A30));
    lv_obj_set_style_border_width(toast, 2, 0);
    lv_obj_set_style_border_color(toast, HEX(0xF08A3C), 0);
    toast_text = ui_text(toast, 110, 29, 200, &inter_17, lv_color_white(), "");
    lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);
    counter = ui_box(lv_layer_top(), 0, 0, SIZE, SIZE, 0, lv_color_black());
    counter_text = ui_text(counter, MID, MID, 400, &race_104, HEX(0xFFC24F), "");
    ui_text(counter, MID, 130, 300, &race_32, lv_color_white(), "Demo");
    lv_obj_add_flag(counter, LV_OBJ_FLAG_HIDDEN);
    cover = ui_box(lv_layer_top(), 0, 0, SIZE, SIZE, 0, lv_color_black());
    lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cover, on_wake, LV_EVENT_PRESSED, NULL);
    rotation = turned;
    turn(rotation == ROTATION_AUTO ? 0 : rotation);
    gauge_ui_show(face);
}

void gauge_ui_show(int face)
{
    current = (face % FACES + FACES) % FACES;
    page = PAGE_FACES;
    slide_stop();
    load(faces[current]);
    lv_screen_load(screens[current]);
}

static void show_link(const gauge_data_t *d)
{
    static const char *const names[] = {"Scanning", "Connecting", "Not OBD", "No ECU", ""};
    ui_set_text(pill_text, names[d->link]);
    lv_obj_set_flag(pill, LV_OBJ_FLAG_HIDDEN,
                    page != PAGE_FACES || faces[current]->own_status || d->link == LINK_LIVE);
}

void gauge_ui_open(page_t p)
{
    slide_stop();
    bool deeper = p > page;
    page = p;
    load(faces[current]);
    if (p != PAGE_FACES) art_load(ART_city), settings_opened(p);
    lv_obj_t *from = lv_screen_active(), *to = p == PAGE_FACES ? screens[current] : settings_screen(p);
    if (from == to) return;
    faces[current]->update(&latest);
    if (p != PAGE_FACES) settings_update(&latest);
    show_link(&latest);
    slide_begin(from, to, deeper ? SLIDE_DOWN : SLIDE_UP);
    slide_end(true);
}

bool gauge_ui_map_visible(void) { return faces[current] == &face_map && page == PAGE_FACES && !slide_active() && lv_obj_has_flag(cover, LV_OBJ_FLAG_HIDDEN); }
static bool nothing_over(void)
{
    lv_obj_t *top = lv_layer_top();
    for (uint32_t i = 0; i < lv_obj_get_child_count(top); i++) if (!lv_obj_has_flag(lv_obj_get_child(top, i), LV_OBJ_FLAG_HIDDEN)) return false;
    return true;
}
bool gauge_ui_map_alone(void) { return gauge_ui_map_visible() && nothing_over(); }

void ui_pixels_changed(lv_obj_t *o, paint_t paint)
{
    const bool direct = lv_obj_get_screen(o) == lv_screen_active() && page == PAGE_FACES && !slide_active() && nothing_over();
    if (!direct || !app_paint(paint)) lv_obj_invalidate(o);
}
int gauge_ui_face(void) { return current; }
uint32_t gauge_ui_channels(void) { return faces[current]->channels; }

void gauge_ui_set_units(bool us)
{
    us_units = us;
    app_units_changed(us);
}

void gauge_ui_update(const gauge_data_t *d)
{
    if (rotation == ROTATION_AUTO && d->up_side >= 0) turn(d->up_side);
    latest = *d;
    notes_update(d);
    app_phones_page(page == PAGE_PHONES);
    if (settings_prompt()) lv_obj_add_flag(cover, LV_OBJ_FLAG_HIDDEN);
    if (slide_active()) return; // the time belongs to the slide
    prepare();
    faces[current]->update(d);
    if (page != PAGE_FACES) settings_update(d);
    if (lv_tick_elaps(toast_since) > 1200) lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);
    show_link(d);
}

bool ui_us(void) { return us_units; }
bool gauge_ui_us(void) { return us_units; }

typedef enum { PLAIN, SPEED, TEMPERATURE, PRESSURE, FLOW } quantity_t;

static quantity_t quantity(channel_t ch)
{
    switch (ch) {
    case CH_SPEED: return SPEED;
    case CH_COOLANT: case CH_INTAKE: case CH_TRANS: return TEMPERATURE;
    case CH_BOOST: case CH_TIRE_FL: case CH_TIRE_FR: case CH_TIRE_RL: case CH_TIRE_RR: return PRESSURE;
    case CH_AIRFLOW: return FLOW;
    default: return PLAIN;
    }
}

float ui_value(const gauge_data_t *d, channel_t ch)
{
    float v = d->v[ch];
    if (!us_units) return v;
    switch (quantity(ch)) {
    case SPEED: return v / 1.609344f;
    case TEMPERATURE: return v * 1.8f + 32;
    case PRESSURE: return v / 6.894757f;
    case FLOW: return v * 60 / 453.59237f;
    default: return v;
    }
}

const char *ui_unit(channel_t ch)
{
    static const char *const names[][2] = {{"", ""}, {"km/h", "mph"}, {"°C", "°F"}, {"kPa", "psi"}, {"g/s", "lb/min"}};
    return names[quantity(ch)][us_units];
}

void ui_set_channel(lv_obj_t *label, const gauge_data_t *d, channel_t ch)
{
    ui_set_number(label, ui_value(d, ch), us_units && quantity(ch) == PRESSURE ? "%.1f" : "%.0f");
}

// The signs have steps of 5; km/h came from mph for the most part
int ui_limit(int kmh) { return us_units ? (int)lroundf(kmh / 1.609344f / 5) * 5 : kmh; }

int ui_over(const gauge_data_t *d)
{
    if (d->limit <= 0 || !(d->v[CH_SPEED] > d->limit + 3)) return 0; // 2 mph
    return LV_MAX(1, (int)lroundf(ui_value(d, CH_SPEED)) - ui_limit(d->limit));
}

void ui_picture(lv_obj_t *scr, art_t picture)
{
    lv_image_set_src(lv_image_create(scr), art(picture));
}

lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

lv_obj_t *ui_text(lv_obj_t *parent, int cx, int cy, int w, const lv_font_t *font, lv_color_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, cx - w / 2, cy - lv_font_get_line_height(font) / 2);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_label_set_text(l, s);
    return l;
}

static void on_draw(lv_event_t *e)
{
    ((void (*)(lv_layer_t *))lv_event_get_user_data(e))(lv_event_get_layer(e));
}

lv_obj_t *ui_canvas(lv_obj_t *scr, void (*draw)(lv_layer_t *layer))
{
    lv_obj_t *o = ui_box(scr, 0, 0, SIZE, SIZE, 0, lv_color_black());
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(o, on_draw, LV_EVENT_DRAW_MAIN, (void *)draw);
    return o;
}

// Straight into the memory that LVGL draws in, which is fast; a picture of its own would be in the slow one.
static void on_pixels(lv_event_t *e)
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
    ((paint_t)lv_event_get_user_data(e))((uint16_t *)layer->draw_buf->data - b->y1 * stride - b->x1, stride, a.x1, a.x2 + 1, a.y1, a.y2 + 1);
}

lv_obj_t *ui_pixels(lv_obj_t *scr, paint_t paint)
{
    lv_obj_t *o = ui_box(scr, 0, 0, SIZE, SIZE, 0, lv_color_black());
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(o, on_pixels, LV_EVENT_DRAW_MAIN, (void *)paint);
    lv_obj_add_event_cb(o, on_pixels, LV_EVENT_COVER_CHECK, (void *)paint);
    return o;
}

lv_obj_t *ui_ring(lv_obj_t *scr, int diameter, int width, lv_color_t color)
{
    lv_obj_t *o = ui_box(scr, MID - diameter / 2, MID - diameter / 2, diameter, diameter, LV_RADIUS_CIRCLE, color);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, width, 0);
    lv_obj_set_style_border_color(o, color, 0);
    return o;
}

void ui_set_text(lv_obj_t *label, const char *s)
{
    // Setting equal text still redraws a label.
    if (strcmp(lv_label_get_text(label), s) != 0) lv_label_set_text(label, s);
}

void ui_color_fuel(lv_obj_t *number, const gauge_data_t *d, lv_color_t usual)
{
    ui_set_color(number, 0, LV_STYLE_TEXT_COLOR, d->v[CH_FUEL] < FUEL_LOW ? HEX(0xFF4040) : usual);
}

void ui_set_color(lv_obj_t *obj, lv_style_selector_t part, lv_style_prop_t which, lv_color_t color)
{
    if (!lv_color_eq(lv_obj_get_style_prop(obj, lv_obj_style_get_selector_part(part), which).color, color))
        lv_obj_set_local_style_prop(obj, which, (lv_style_value_t){.color = color}, part);
}

void ui_set_number(lv_obj_t *label, float v, const char *format)
{
    char s[24];
    if (isnan(v)) snprintf(s, sizeof s, "--");
    else snprintf(s, sizeof s, format, v);
    ui_set_text(label, strcmp(s, "-0") == 0 ? "0" : strcmp(s, "-0.0") == 0 ? "0.0" : s);
}

void ui_line(lv_layer_t *layer, float x0, float y0, float x1, float y1, int width, lv_color_t color)
{
    // The screen is drawn in strips; most lines of a dial are not in the present one.
    const lv_area_t *clip = &layer->_clip_area;
    if (fmaxf(x0, x1) + width < clip->x1 || fminf(x0, x1) - width > clip->x2 ||
        fmaxf(y0, y1) + width < clip->y1 || fminf(y0, y1) - width > clip->y2) return;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color;
    d.width = width;
    d.p1.x = lroundf(x0), d.p1.y = lroundf(y0);
    d.p2.x = lroundf(x1), d.p2.y = lroundf(y1);
    lv_draw_line(layer, &d);
}

void ui_radial(lv_layer_t *layer, float angle, int r0, int r1, int width, lv_color_t color)
{
    float c = cosf(angle * (float)M_PI / 180), s = sinf(angle * (float)M_PI / 180);
    ui_line(layer, MID + r0 * c, MID + r0 * s, MID + r1 * c, MID + r1 * s, width, color);
}

void ui_ring_changed(lv_obj_t *layer, float from, float to, int r0, int r1)
{
    if (from > to) {
        const float swap = from;
        from = to, to = swap;
    }
    for (float a = from; a < to; a += 12) {
        const float ends[2] = {a, LV_MIN(a + 12, to)};
        lv_area_t box = {SIZE, SIZE, 0, 0};
        for (int i = 0; i < 4; i++) {
            int x, y;
            ui_point(ends[i / 2], i % 2 ? r1 : r0, &x, &y);
            box.x1 = LV_MIN(box.x1, x - 7), box.x2 = LV_MAX(box.x2, x + 7);
            box.y1 = LV_MIN(box.y1, y - 7), box.y2 = LV_MAX(box.y2, y + 7);
        }
        lv_obj_invalidate_area(layer, &box);
    }
}

void ui_point(float angle, int r, int *x, int *y)
{
    *x = lroundf(MID + r * cosf(angle * (float)M_PI / 180));
    *y = lroundf(MID + r * sinf(angle * (float)M_PI / 180));
}

static void draw_needle(lv_event_t *e)
{
    const needle_t *n = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    const float c = cosf(n->angle * (float)M_PI / 180), s = sinf(n->angle * (float)M_PI / 180), w = n->width / 2.0f;
    lv_draw_triangle_dsc_t d;
    for (int shadow = 1; shadow >= 0; shadow--) {
        const float x = n->cx + shadow * 3, y = n->cy + shadow * 4;
        const float p[4][2] = {{x - n->tail * c - w * s, y - n->tail * s + w * c}, {x - n->tail * c + w * s, y - n->tail * s - w * c},
                               {x + n->tip * c + 1.2f * s, y + n->tip * s - 1.2f * c}, {x + n->tip * c - 1.2f * s, y + n->tip * s + 1.2f * c}};
        lv_draw_triangle_dsc_init(&d);
        d.color = shadow ? lv_color_black() : n->color;
        d.opa = shadow ? LV_OPA_30 : LV_OPA_COVER;
        for (int half = 0; half < 2; half++) {
            const int corners[3] = {0, 1 + half, 2 + half};
            for (int i = 0; i < 3; i++) d.p[i].x = p[corners[i]][0], d.p[i].y = p[corners[i]][1];
            lv_draw_triangle(layer, &d);
        }
    }
}

// Only the area around the needle is drawn again.
static void needle_changed(const needle_t *n)
{
    const float c = cosf(n->angle * (float)M_PI / 180), s = sinf(n->angle * (float)M_PI / 180);
    const int x0 = n->cx - n->tail * c, y0 = n->cy - n->tail * s, x1 = n->cx + n->tip * c, y1 = n->cy + n->tip * s, m = n->width + 6;
    const lv_area_t a = {LV_MIN(x0, x1) - m, LV_MIN(y0, y1) - m, LV_MAX(x0, x1) + m, LV_MAX(y0, y1) + m};
    lv_obj_invalidate_area(n->layer, &a);
}

void ui_needle(lv_obj_t *scr, needle_t *n)
{
    n->layer = ui_box(scr, 0, 0, SIZE, SIZE, 0, lv_color_black());
    lv_obj_set_style_bg_opa(n->layer, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(n->layer, draw_needle, LV_EVENT_DRAW_MAIN, n);
}

void ui_needle_to(needle_t *n, float angle)
{
    if (fabsf(angle - n->angle) < 0.3f) return;
    needle_changed(n);
    n->angle = ui_ease(n->angle, angle);
    needle_changed(n);
}

float ui_ease(float from, float to)
{
    if (isnan(to)) to = 0;
    return fabsf(to - from) < 0.2f ? to : from + (to - from) * 0.3f;
}
