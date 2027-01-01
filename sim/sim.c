#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "button.h"
#include "demo.h"
#include "phone_link.h"
#include "blips.h"
#include "card.h"
#include "gauge.h"
#include "lvgl.h"
#include "raster.h"
#include "rotate.h"

#define N 466
#define LAST 19 // face
#define MAP_FACE 8
static uint16_t fb[N * N];

static void flush(lv_display_t *d, const lv_area_t *area, uint8_t *pixels)
{
    lv_area_t turned = *area, *a = &turned;
    const uint8_t *px = rotate_strip(a, pixels);
    int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(&fb[y * N + a->x1], px + (y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
}

void display_frame(void (*draw)(uint16_t *pixels, int top, int bottom))
{
    draw(fb, 0, N);
    for (int i = 0; i < N * N; i++) fb[i] = __builtin_bswap16(fb[i]);
}

static void shot(const char *path, gauge_data_t d)
{
    gauge_ui_update(&d);
    lv_refr_now(NULL);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6 %d %d 255\n", N, N);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            uint16_t p = fb[y * N + x];
            if (hypot(x - 232.5, y - 232.5) > 233) p = 0x8410; // outside the glass
            fputc((p >> 11) * 255 / 31, f), fputc((p >> 5 & 63) * 255 / 63, f), fputc((p & 31) * 255 / 31, f);
        }
    fclose(f);
}

// What the user interface asks of the application

static bool us, scanning, have_paired;
static device_t chosen;
static int zeroed;
static const device_t nearby[] = {
    {0, {1}, -58, true, "IOS-Vlink"}, {0, {2}, -71, false, "Living Room TV"}, {0, {3}, -80, true, "OBDII BLE"},
    {0, {4}, -86, false, "Headphones, long name"}, {0, {5}, -90, false, "Watch"}};

void app_zero_g(void) { zeroed++; }
void app_units_changed(bool on) { us = on; }
static int brightness, map_style;
void app_map_style_changed(int s) { map_style = s; }
bool app_paint(void (*paint)(uint16_t *pixels, int stride, int left, int right, int top, int bottom)) { (void)paint; return false; }
static int reconnects;
void app_brightness_changed(int percent) { brightness = percent; }
void app_reconnect(void) { reconnects++; }
static int gas;
void app_find_gas(void) { gas++; }
static int rotation_setting, turned;
void app_rotation_changed(int r) { rotation_setting = r; }
void app_turned(int q) { turned = q; }
void app_scan(bool on) { scanning = on; }
bool app_scanning(void) { return scanning; }
int app_devices(device_t *out, int max) { (void)max; memcpy(out, nearby, sizeof nearby); return 5; }
bool app_paired(device_t *out) { *out = chosen; return have_paired; }
void app_pair(const device_t *d) { chosen = *d, have_paired = true, scanning = false; }
void app_forget(void) { have_paired = false; }
static pairing_t pairing = PAIRING_START;
void app_phones(pairing_t *out) { *out = pairing; }
void app_phones_page(bool open) { pairing.open = open; }
void app_phone_answer(bool yes) { pairing_answer(&pairing, yes); }
void app_phone_unpair(int i) { pairing_remove(&pairing, i); }

// A scripted finger

static uint32_t now;
static lv_point_t finger;
static bool down;
static uint32_t tick(void) { return now; }
static void read_finger(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point = finger;
    d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void run(int ms) { for (; ms > 0; ms -= 5) now += 5, lv_timer_handler(); }
static void drag(int x0, int y0, int x1, int y1, int ms)
{
    down = true;
    for (int t = 0; t <= ms; t += 10) {
        finger.x = x0 + (x1 - x0) * t / ms, finger.y = y0 + (y1 - y0) * t / ms;
        run(10);
    }
    down = false;
    run(600); // the sweep takes 220 ms
}
static void tap(int x, int y) { drag(x, y, x, y, 60); }

// The picture follows the finger, and a swipe is not a tap.
static void test_slide(const gauge_data_t *live)
{
    static uint16_t before[N * N];
    gauge_ui_show(1);
    gauge_ui_update(live);
    lv_refr_now(NULL);
    memcpy(before, fb, sizeof fb);
    down = true, finger = (lv_point_t){300, 240};
    run(40);
    for (int x = 300; x >= 200; x -= 5) finger.x = x, run(40); // slow, to the left
    gauge_ui_update(live);
    lv_refr_now(NULL);
    for (int y = 0; y < N; y++) assert(!memcmp(&fb[y * N], &before[y * N + 100], (N - 100) * 2));
    down = false;
    run(500);
    assert(gauge_ui_face() == 1);                       // not far enough: back
    gauge_ui_update(live);
    lv_refr_now(NULL);
    assert(!memcmp(before, fb, sizeof fb));
    drag(300, 240, 270, 240, 60);
    assert(gauge_ui_face() == 2);                       // a flick
    drag(150, 240, 330, 240, 900);
    assert(gauge_ui_face() == 1);                       // slow and far
    for (int i = 0; i < 3; i++) {                       // faster than the slides
        down = true;
        for (int x = 300; x > 200; x -= 10) finger.x = x, run(10);
        down = false;
        run(80);
    }
    run(500);
    assert(gauge_ui_face() == 4);
    const int z = zeroed, style_before = map_style;
    gauge_ui_show(5);
    run(50);
    drag(300, 240, 200, 240, 100), drag(200, 240, 300, 240, 100);
    drag(300, 240, 260, 240, 900);                      // begun and taken back
    assert(gauge_ui_face() == 5 && zeroed == z);
    gauge_ui_show(MAP_FACE);
    run(50);
    drag(300, 240, 200, 240, 100), drag(200, 240, 300, 240, 100);
    assert(gauge_ui_face() == MAP_FACE && map_style == style_before);
    down = true;                                        // a button in the middle of a drag
    for (int x = 300; x > 240; x -= 5) finger.x = x, run(20);
    gauge_ui_press(BUTTON_BOOT, PRESS_SINGLE);
    run(300);
    down = false;
    run(500);
    assert(!gauge_ui_map_visible() && gauge_ui_face() >= 0 && gauge_ui_face() <= LAST);
    // Each face has its pictures after a swipe to it, from both sides, and still has them when those of its neighbors are there.
    for (int left = 1; left >= 0; left--)
        for (int i = 0; i <= LAST; i++) {
            const int from = gauge_ui_face();
            drag(left ? 300 : 200, 240, left ? 200 : 300, 240, 60);
            const int face = gauge_ui_face();
            assert(face == (from + (left ? 1 : LAST)) % (LAST + 1));
            for (int k = 0; k < 60; k++) gauge_ui_update(live), run(20);
            if (face == MAP_FACE) continue;
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(NULL);
            memcpy(before, fb, sizeof fb);
            gauge_ui_show(face); // gets the pictures again if they are gone
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(NULL);
            assert(!memcmp(before, fb, sizeof fb));
        }
    puts("slide: all checks passed");
}

static void test_touch(const gauge_data_t *live)
{
    lv_tick_set_cb(tick);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_finger);
    gauge_ui_show(0);
    run(100);

    drag(350, 240, 120, 240, 150);
    assert(gauge_ui_face() == 1);
    drag(120, 240, 350, 240, 150);
    drag(120, 240, 350, 240, 150);
    assert(gauge_ui_face() == LAST);           // around the end
    lv_obj_t *clock = lv_screen_active();

    drag(233, 120, 233, 350, 150);          // down: settings
    lv_obj_t *settings = lv_screen_active();
    assert(settings != clock);
    tap(310, 78);
    assert(us);
    tap(150, 78);
    drag(380, 231, 233, 200, 200);          // slanted: only the slider moves
    assert(lv_screen_active() == settings && brightness > 40 && brightness < 65);
    drag(233, 231, 10, 231, 200);
    assert(brightness == BRIGHTNESS_MIN);
    drag(80, 231, 460, 231, 200);
    assert(brightness == 100);
    assert(!us);
    tap(148, 312);                          // Adapter
    lv_obj_t *bluetooth = lv_screen_active();
    assert(bluetooth != settings);
    gauge_ui_update(live);
    run(50);
    tap(160, 364);
    assert(scanning);
    tap(200, 84 + 56 * 2 + 25);             // third row
    assert(have_paired && !strcmp(chosen.name, "OBDII BLE") && !scanning);
    tap(300, 364);
    assert(!have_paired);
    tap(233, 418);
    assert(lv_screen_active() == settings);
    drag(233, 400, 233, 330, 60);           // too short for a swipe
    drag(420, 330, 420, 130, 150);          // up: back to the face
    assert(lv_screen_active() == clock);

    drag(233, 233, 233, 233, 700);          // hold: settings
    assert(lv_screen_active() == settings);
    tap(233, 385);
    assert(lv_screen_active() == clock);
    gauge_ui_show(5);
    run(50);
    tap(233, 233);
    assert(zeroed == 1);
    puts("touch: all checks passed");
}

// Where a point of the picture is on the panel
static lv_point_t on_panel(int x, int y, int q)
{
    for (; q > 0; q--) { int old = x; x = N - 1 - y, y = old; }
    return (lv_point_t){x, y};
}

static void upright_glass(uint16_t *out, int q)
{
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            const lv_point_t p = on_panel(x, y, q);
            out[y * N + x] = fb[p.y * N + p.x];
        }
}

static pair_answer_t phone_asks(char key, const char *name)
{
    char m[1 + PHONE_KEY + 24];
    memset(m, key, sizeof m);
    pairing_connected(&pairing, true);
    return pairing_message(&pairing, (uint8_t *)m, 1 + PHONE_KEY + snprintf(m + 1 + PHONE_KEY, 24, "%s", name) + 1);
}

// A new phone: the question, and the page to unpair it
static void test_phones(const gauge_data_t *live)
{
    gauge_ui_show(1);
    gauge_ui_press(BUTTON_PWR, PRESS_SINGLE); // the screen is off, and the question wakes it
    assert(phone_asks('a', "Pixel 9 Pro") == PAIR_WAIT);
    shot("prompt_phone.ppm", *live);
    assert(lv_obj_get_child_count(lv_layer_top()) && !pairing.phones.count);
    drag(300, 240, 150, 240, 100);
    assert(gauge_ui_face() == 1); // the face does not get it
    tap(155, 288);                // No
    assert(!pairing.asking && pairing.refused && !pairing.phones.count);
    phone_asks('a', "Pixel 9 Pro");
    gauge_ui_update(live);
    tap(310, 288);                // Pair
    assert(pairing.phones.count == 1 && pairing.current == 0);
    gauge_ui_update(live);
    drag(300, 240, 150, 240, 100);
    assert(gauge_ui_face() == 2); // the question is gone
    assert(phone_asks('b', "iPhone") == PAIR_CLOSED); // not during a drive
    gauge_ui_open(PAGE_SETTINGS);
    run(600);
    tap(310, 313);
    gauge_ui_update(live);
    assert(pairing.open && phone_asks('b', "iPhone") == PAIR_WAIT);
    gauge_ui_update(live);
    tap(310, 288);
    assert(pairing.phones.count == 2 && pairing.current == 1);
    shot("page_phones.ppm", *live);
    tap(200, 133);
    shot("page_phones_sure.ppm", *live);
    assert(pairing.phones.count == 2);
    tap(200, 191);                // another one: once is not enough
    assert(pairing.phones.count == 2);
    run(4100);
    gauge_ui_update(live);
    tap(200, 191);                // too late for a second tap
    assert(pairing.phones.count == 2);
    tap(200, 191);
    assert(pairing.phones.count == 1 && pairing.refused && pairing.phones.list[0].key[0] == 'a');
    gauge_ui_update(live);
    tap(200, 133), tap(200, 133);
    assert(!pairing.phones.count);
    shot("page_phones_none.ppm", *live);
    tap(233, 385);                // Back, and Done
    gauge_ui_update(live);
    assert(!pairing.open);
    tap(233, 385);
    drag(300, 240, 150, 240, 100);
    assert(gauge_ui_face() == 3);
    puts("phones: all checks passed");
}

// The settings come from above, and go there again.
static void test_way_to_settings(const gauge_data_t *live, int q)
{
    static uint16_t face[N * N], settings[N * N], glass[N * N];
    gauge_ui_update(live);
    lv_refr_now(NULL);
    upright_glass(face, q);
    for (int back = 0; back < 2; back++) {
        gauge_ui_open(back ? PAGE_FACES : PAGE_SETTINGS);
        run(40);
        static uint16_t middle[N * N];
        upright_glass(middle, q);
        run(600);
        gauge_ui_update(live);
        lv_refr_now(NULL);
        upright_glass(glass, q);
        if (back) assert(!memcmp(glass, face, sizeof face));
        else memcpy(settings, glass, sizeof glass);
        int shift = 1; // so many rows of the settings are there
        while (shift < N && (memcmp(middle, settings + (N - shift) * N, shift * N * 2) || memcmp(middle + shift * N, face, (N - shift) * N * 2))) shift++;
        assert(shift < N);
    }
}

static void test_rotation(gauge_data_t live)
{
    static uint16_t upright[N * N], next[N * N];
    gauge_ui_show(2);
    run(50);
    gauge_ui_update(&live);
    lv_refr_now(NULL);
    memcpy(next, fb, sizeof fb);
    gauge_ui_show(1);
    run(50);
    gauge_ui_update(&live);
    lv_refr_now(NULL);
    memcpy(upright, fb, sizeof fb);
    for (int q = 1; q <= 4; q++) {
        gauge_ui_set_rotation(q % 4);
        assert(rotation_setting == q % 4 && turned == q % 4);
        lv_refr_now(NULL);
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                lv_point_t p = on_panel(x, y, q % 4);
                assert(fb[p.y * N + p.x] == upright[y * N + x]);
            }
        test_way_to_settings(&live, q % 4);
        // In the middle of a slide: both faces, side by side
        for (int way = 0; way <= 100; way += 10) {
            const lv_point_t p = on_panel(300 - way, 240, q % 4);
            down = true, finger = p;
            run(40);
        }
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                const lv_point_t p = on_panel(x, y, q % 4);
                assert(fb[p.y * N + p.x] == (x < N - 100 ? upright[y * N + x + 100] : next[y * N + x - (N - 100)]));
            }
        down = false;
        run(600);
        assert(gauge_ui_face() == 1);
        // A swipe to the left as the driver sees it, and a tap on "270°"
        lv_point_t a = on_panel(350, 240, q % 4), b = on_panel(120, 240, q % 4);
        drag(a.x, a.y, b.x, b.y, 150);
        assert(gauge_ui_face() == 2);
        gauge_ui_open(PAGE_SETTINGS);
        run(600);
        a = on_panel(56 + 3 * 72 + 33, 161, q % 4);
        tap(a.x, a.y);
        assert(turned == 3);
        gauge_ui_show(1);
        run(50);
    }
    gauge_ui_set_rotation(ROTATION_AUTO);
    live.up_side = 2;
    gauge_ui_update(&live);
    assert(turned == 2);
    live.up_side = -1; // flat: stays
    gauge_ui_update(&live);
    assert(turned == 2);
    gauge_ui_set_rotation(0);
    puts("rotation: all checks passed");
}

// Levels as text, 20 ms each: '#' pressed, '.' released. Returns the presses seen.
static const char *presses(const char *levels)
{
    static char seen[16];
    button_state_t b = {0};
    int n = 0;
    for (; *levels; levels++) {
        press_t p = button_update(&b, *levels == '#', 20);
        if (p != PRESS_NONE) seen[n++] = "-SDL"[p];
    }
    seen[n] = 0;
    return seen;
}

static int messages[MAP_DEMO + 1], goals; // from the demo, by type
void phone_link_inject(uint8_t type, const uint8_t *data, size_t size)
{
    messages[type]++;
    if (type == MAP_TURN && size == 0) goals++;
    assert(map_message(type, data, size));
}

bool phone_link_connected(void) { return false; }

static bool pressed_both(const char *boot, const char *pwr, const char *seen)
{
    button_state_t b[2] = {0};
    int held = 0, times = 0, n = 0;
    for (int i = 0; boot[i]; i++) {
        const bool down[] = {boot[i] == '#', pwr[i] == '#'};
        times += button_both(b, down, &held);
        for (int k = 0; k < 2; k++) {
            const press_t p = button_update(&b[k], down[k], 20);
            if (p != PRESS_NONE) assert("-SDL"[p] == seen[n++]);
        }
    }
    assert(!seen[n] && times < 2);
    return times;
}

static void test_demo(const gauge_data_t *none)
{
    assert(pressed_both("....#####..........................", "......#####........................", ""));
    assert(pressed_both("....####################################################....................",
                        "......####..####............................................................", ""));
    assert(!pressed_both("....#####............................", "...............#####.................", "SS"));

    gauge_ui_show(5);
    gauge_ui_demo(true);
    demo_begin();
    map_place_t place;
    const bool known = map_last(&place);
    bool seen[LAST + 1] = {0};
    float fastest = 0, best = NAN;
    int turns = 0, themes = 0;
    const int theme = map_style;
    bool banner = false;
    for (int ms = 0; ms < 240000; ms += 33) {
        gauge_data_t d = *none;
        demo_tick(&d);
        assert(d.link == LINK_LIVE);
        for (int i = 0; i < CH_COUNT; i++) assert(!isnan(d.v[i]));
        assert(d.v[CH_FUEL] > 60 && fabsf(d.v[CH_SPEED] - map_info()->speed) < 36);
        assert(d.v[CH_RPM] < 6600 && fabsf(d.g_forward) < 1 && fabsf(d.g_right) < 1);
        if (ms / 33 == 60) shot("demo_count.ppm", d), assert(d.v[CH_SPEED] == 0 && !gauge_ui_map_alone());
        if (ms > 9300 && ms < 9350) assert(d.v[CH_SPEED] == 0);
        if (ms > 12000 && ms < 12050) assert(d.v[CH_SPEED] > 20);
        static int last_theme = -1;
        if (map_style != last_theme) themes++, last_theme = map_style;
        fastest = fmaxf(fastest, d.v[CH_SPEED]);
        if (!isnan(d.sprint.best.meters)) best = d.sprint.best.seconds;
        seen[gauge_ui_face()] = true;
        gauge_ui_update(&d);
        run(33);
        if (gauge_ui_map_visible() && map_info()->turn_meters >= 0) turns++;
        if (getenv("DEMO") && ms % 990 == 0) {
            uint8_t say[DEMO_SAYS];
            demo_say(say);
            const int part = say[1] | say[2] << 8;
            printf("%3d s, face %2d, %5.1f%%, %5.1f km/h, %4.0f rpm, gear %.0f, g %.2f %.2f, turn %d m %s, sprint %.1f %.0f\n", ms / 1000, gauge_ui_face(), part / 655.35, d.v[CH_SPEED],
                   d.v[CH_RPM], d.v[CH_GEAR], d.g_forward, d.g_right, map_info()->turn_meters, map_info()->street, d.sprint.last.seconds, d.sprint.last.meters);
        }
        if (goals && !banner) banner = true, assert(gauge_ui_map_visible() && !gauge_ui_map_alone()), shot("demo.ppm", d);
        if (ms / 33 == 1000) { // the settings are open: it waits
            const int face = gauge_ui_face();
            gauge_ui_open(PAGE_SETTINGS);
            run(400);
            for (int i = 0; i < 400; i++) demo_tick(&d), run(33);
            assert(gauge_ui_face() == face);
            gauge_ui_open(PAGE_FACES);
            run(400);
        }
    }
    for (int i = 0; i <= LAST; i++) assert(seen[i]);
    assert(fastest > 105 && best > 5 && best < 8);
    assert(messages[MAP_POSITION] > 20 && messages[MAP_ARROW] >= 1 && turns > 100 && themes > 6 && banner && goals >= 1);
    map_place_t now;
    assert(map_last(&now) == known && (!known || (now.x == place.x && now.y == place.y))); // it does not count as a real place
    gauge_ui_demo(false);
    gauge_ui_set_map_style(theme);
    assert(map_message(MAP_ZOOM, (const uint8_t[]){0, 0}, 2)); // as main.c does
    assert(gauge_ui_face() == 5);
    run(1300);
    puts("demo: all checks passed");
}

static void test_buttons(const gauge_data_t *live)
{
    #define GAP "...................." // 400 ms
    #define HOLD "########################################" // 800 ms
    assert(!strcmp(presses(GAP "#####" GAP), "S"));
    assert(!strcmp(presses(GAP "#####.....#####" GAP), "D"));
    assert(!strcmp(presses(GAP "#####" GAP "#####" GAP), "SS"));
    assert(!strcmp(presses(GAP "####....####....####" GAP), "DS"));
    assert(!strcmp(presses(GAP HOLD HOLD GAP), "L"));
    assert(!strcmp(presses(GAP "#####....." HOLD GAP), "L"));
    assert(!strcmp(presses(GAP "#.#...#" GAP), ""));          // contact noise
    assert(!strcmp(presses(HOLD GAP "#####" GAP), "S"));      // held during start

    gauge_ui_show(LAST);
    gauge_ui_press(BUTTON_BOOT, PRESS_SINGLE);
    run(600);
    assert(gauge_ui_face() == 0);
    gauge_ui_press(BUTTON_BOOT, PRESS_DOUBLE);
    assert(us);
    shot("toast.ppm", *live);
    gauge_ui_press(BUTTON_BOOT, PRESS_DOUBLE);
    gauge_ui_press(BUTTON_BOOT, PRESS_LONG);
    assert(!us && reconnects == 1);
    const int steps[] = {60, 30, 10, 100, 60};
    for (int i = 0; i < 5; i++) {
        gauge_ui_press(BUTTON_PWR, PRESS_DOUBLE);
        assert(brightness == steps[i]);
    }
    gauge_ui_set_brightness(45);
    gauge_ui_press(BUTTON_PWR, PRESS_DOUBLE);
    assert(brightness == 30);
    gauge_ui_set_brightness(100);
    gauge_ui_press(BUTTON_PWR, PRESS_LONG); // the power chip acts, not the gauge
    run(1300);
    gauge_ui_update(live);
    lv_refr_now(NULL);
    assert(fb[233 * N + 100] != 0);

    for (int way = 0; way < 3; way++) {
        gauge_ui_press(BUTTON_PWR, PRESS_SINGLE);
        gauge_ui_update(live);
        lv_refr_now(NULL);
        for (int i = 0; i < N * N; i++) assert(fb[i] == 0);
        if (way == 0) gauge_ui_press(BUTTON_PWR, PRESS_SINGLE);
        if (way == 1) gauge_ui_press(BUTTON_BOOT, PRESS_SINGLE);
        if (way == 2) drag(350, 240, 120, 240, 150);
        lv_refr_now(NULL);
        assert(gauge_ui_face() == 0 && fb[233 * N + 100] != 0); // awake, same face
    }
    puts("buttons: all checks passed");
}

// The map face with real roads: files in sim/demo, made by "./gradlew :shared:tool --args=tile ..." of the phone app.

static void send_position(double lat, double lon, double heading, double kmh)
{
    const double world = 1 << 26;
    int32_t x = (lon + 180) / 360 * world * 16, y = (1 - asinh(tan(lat * M_PI / 180)) / M_PI) / 2 * world * 16;
    int h = heading * 100, s = kmh / 3.6 * 100, m = cos(lat * M_PI / 180) * 40075016.7 / world * 10000;
    uint8_t p[14] = {x, x >> 8, x >> 16, x >> 24, y, y >> 8, y >> 16, y >> 24, h, h >> 8, s, s >> 8, m, m >> 8};
    assert(map_message(MAP_POSITION, p, sizeof p));
}

// As from a phone that replays a drive
static void send_replay(double lat, double lon, double heading, double kmh, int pace)
{
    const double world = 1 << 26;
    int32_t x = (lon + 180) / 360 * world * 16, y = (1 - asinh(tan(lat * M_PI / 180)) / M_PI) / 2 * world * 16;
    int h = heading * 100, s = round(kmh / 3.6 * 100), m = cos(lat * M_PI / 180) * 40075016.7 / world * 10000;
    uint8_t p[15] = {x, x >> 8, x >> 16, x >> 24, y, y >> 8, y >> 16, y >> 24, h, h >> 8, s, s >> 8, m, m >> 8, pace};
    assert(map_message(MAP_POSITION, p, sizeof p));
}

static raster_t *raster;

bool app_map_direct(bool signs) { (void)signs; return false; }

void app_map_paint(uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    if (!raster) raster = raster_new();
    for (int y = top; y < bottom; y += 13) map_paint(raster, pixels, stride, left, right, y, y + 13 < bottom ? y + 13 : bottom);
}

static void paint_all(uint16_t *pixels) // without the signs
{
    const struct layer *signs = map_set_signs(NULL);
    app_map_paint(pixels, N, 0, N, 0, N);
    map_set_signs(signs);
}

static bool draw_map(uint16_t *pixels)
{
    const map_frame_t f = map_begin(0);
    if (f == MAP_NOTHING) return false;
    if (f == MAP_NEW) paint_all(pixels);
    assert(map_begin(0) == MAP_SAME); // nothing moves
    return true;
}

// The picture that is turned must look like the one that is drawn. Leaves the map as it was.
// The short cut for parts of one color must not change a pixel
static void test_flat(void)
{
    static uint16_t wide_picture[MAP_WIDE * MAP_WIDE], flat[MAP_WIDE / 8 * MAP_WIDE / 8], none[MAP_WIDE / 8 * MAP_WIDE / 8], a[N * N], b[N * N];
    for (int i = 0; i < 400; i++) { // rectangles of any size
        const int w = 1 + rand() % 90, h = 1 + rand() % 90, x = rand() % (MAP_WIDE - w), y = rand() % (MAP_WIDE - h), color = 2 + rand() % 65000;
        for (int k = 0; k < h; k++) for (int j = 0; j < w; j++) wide_picture[(y + k) * MAP_WIDE + x + j] = color;
    }
    raster_flat(wide_picture, flat);
    int found = 0;
    for (size_t i = 0; i < sizeof none / sizeof *none; i++) found += flat[i] != 1, none[i] = 1; // 1: not of one color
    assert(found > 500);
    raster_t *r = raster_new();
    for (int i = 0; i < 40; i++) {
        const float turn = i * 0.17f, scale = 0.9f + i % 5 * 0.05f, along = scale * cosf(turn), down = scale * sinf(turn);
        for (int k = 0; k < 2; k++)
            for (int top = 0; top < N; top += 24) {
                const int bottom = top + 24 < N ? top + 24 : N;
                raster_over(r, k ? b : a, N, 0, N, top, bottom);
                raster_turn(r, wide_picture, k ? none : flat, NULL, 320 - 233 * along + 233 * down, 320 - 233 * down - 233 * along, along, down);
            }
        assert(!memcmp(a, b, sizeof a));
    }
}

static void test_wide(uint16_t *pixels, const char *name)
{
    static raster_t *wide;
    static uint16_t turned[N * N];
    if (!wide) wide = raster_new_wide();
    for (int i = 0; i < 3 && map_wide_wanted(); i++) { // the first may be of an earlier place
        while (map_wide_paint(wide)) {}
        assert(map_begin(0) == MAP_NEW);
    }
    assert(map_turned());
    paint_all(turned);
    long all = 0, off = 0, far = 0;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            if (hypot(x + 0.5 - N / 2, y + 0.5 - N / 2) > N / 2 - 1) continue;
            const uint16_t p = pixels[y * N + x], q = turned[y * N + x];
            const int d = abs((p >> 11) - (q >> 11)) + abs((p >> 6 & 31) - (q >> 6 & 31)) + abs((p & 31) - (q & 31));
            all++, off += d, far += d > 24;
        }
    printf("%s: turned picture differs by %.2f of 93, %.2f %% of the pixels by more than 24\n", name, (double)off / all, 100.0 * far / all);
    assert((double)off / all < 1.5 && far < all / 50);
    memcpy(pixels, turned, sizeof turned);
}

// A drive with a turn: the wide picture always reaches all of the glass, also when it needs a second to draw
static void test_wide_drive(void)
{
    static raster_t *wide;
    if (!wide) wide = raster_new_wide();
    int frames = 0, turned = 0, wides = 0, busy = 0;
    double lat = 37.795, lon = -122.44, heading = 80;
    const double kmh = 120;
    for (int t = 0; t < 40 * 30; t++) {
        if (t % 30 == 0) {
            if (t / 30 % 10 >= 6) heading += 30;
            lat += cos(heading * M_PI / 180) * kmh / 3.6 / 111195, lon += sin(heading * M_PI / 180) * kmh / 3.6 / 111195 / cos(lat * M_PI / 180);
            send_position(lat, lon, fmod(heading, 360), kmh);
        }
        const map_frame_t f = map_begin(1 / 30.0f);
        if (map_wide_wanted() && ++busy == 30) {
            while (map_wide_paint(wide)) {}
            busy = 0, wides++;
        }
        if (f == MAP_NEW && t > 90) frames++, turned += map_turned();
    }
    printf("drive: %d of %d pictures turned, %d wide pictures in 40 s\n", turned, frames, wides);
    assert(turned > frames * 0.98 && wides < 30);
}

static void send_arrow(void) // a right turn
{
    static uint16_t big[N * N];
    raster_begin(raster, big, 200, 200 + MAP_ICON, 0);
    const point_t p[] = {{14, 58}, {14, 34}, {18, 26}, {26, 22}, {46, 22}};
    for (int i = 0; i < 4; i++) raster_line(raster, (point_t){p[i].x + 200, p[i].y + 200}, (point_t){p[i + 1].x + 200, p[i + 1].y + 200}, 9, 0xFFFF);
    const point_t head[] = {{42, 6}, {61, 22}, {42, 38}};
    for (int i = 0; i < 3; i++) raster_area_point(raster, (point_t){head[i].x + 200, head[i].y + 200}, i == 0);
    raster_area_fill(raster, 0xFFFF);
    uint8_t packed[MAP_ICON * MAP_ICON / 2];
    for (int i = 0; i < MAP_ICON * MAP_ICON; i += 2) {
        int at = (200 + i / MAP_ICON) * N + 200 + i % MAP_ICON;
        packed[i / 2] = (big[at] & 31) >> 1 | (big[at + 1] & 31) >> 1 << 4;
    }
    assert(map_message(MAP_ARROW, packed, sizeof packed));
}

// Route.piece() of the phone app made this from sim/demo/san_francisco.txt: 500 m behind the car to 2.5 km ahead.
static const char piece[] =
    "78bba30053b58b013d0a530c7714711273141702270823064d0c7112731271147112270621067b1479127b147914350a290607270b4d0735116d0f6b"
    "030d031f072900070105116d116b116d030d052b0727000703130f6d0f6d0f6d0107051f052300091377117313730007052105250107000707330f61"
    "0f610f5f010703210527010507350f610f630f63010705210529117313731173073724056c0f6e116c116e116c0f1003400932074e0b7e137c157e13"
    "7e137c1312016811600d1003640f640f660f680f6611680f660f460b3c096e116e0f18031a031c011c001a021e061c0a1a0a180c140c120c16105646"
    "46384436524456445442544454445442100e100c1208120610040e020c000c000c00480b4a0b5a0d580f580d560d1a030a000a000c060a06080c040e"
    "061c1060106a126c0c4e106610660c4a0c4a05300c3e10460c4812761474062a0620106a1478127a020808320626020c02080c520e5208380a400a3e"
    "06241f045d105f0e5d105d10";

// Speed limit, lanes and notes, over the map that shows
// The parts that go to the glass, with what was there: the same as the whole picture
static void test_parts(void)
{
    static uint16_t whole[N * N], glass[N * N], strip[N * 24 + 24];
    raster_t *r = raster_new();
    int most = 0, sent = 0;
    for (int all = 1; all >= 0; all--)
        for (int top = 0; top < N; top += 24) {
            const int bottom = top + 24 < N ? top + 24 : N;
            int16_t from[3], to[3];
            const int n = map_parts(top, bottom, all, from, to);
            most = n > most ? n : most;
            map_paint(r, whole, N, 0, N, top, bottom);
            for (int k = 0; k < n; k++) {
                const int stride = to[k] - from[k];
                assert(!(from[k] & 1) && !(to[k] & 1) && stride > 0);
                map_paint(r, strip - top * stride - from[k], stride, from[k], to[k], top, bottom);
                for (int y = top; y < bottom; y++) memcpy(glass + y * N + from[k], strip + (y - top) * stride, stride * 2);
                if (!all) sent += stride * (bottom - top);
            }
            for (int y = top; y < bottom; y++) for (int x = 0; x < N; x++) if (hypot(x - 232.5, y - 232.5) < 232) {
                const int a = whole[y * N + x], b = glass[y * N + x]; // the rounding may differ by a little
                assert(abs((a >> 11) - (b >> 11)) < 3 && abs((a >> 5 & 63) - (b >> 5 & 63)) < 4 && abs((a & 31) - (b & 31)) < 3);
            }
        }
    printf("signs: %d parts, %d %% of the pixels are sent\n", most, sent * 100 / (N * N));
    assert(most > 1);
}

static void test_signs(gauge_data_t d)
{
    assert(map_message(MAP_ZOOM, (const uint8_t *)"\xe8\x03", 2) && map_message(MAP_ZOOM, (const uint8_t *)"\0\0", 2) && !map_message(MAP_ZOOM, NULL, 0));
    const uint8_t lanes[] = {LANE_LEFT, LANE_LEFT | LANE_AHEAD, LANE_AHEAD, LANE_AHEAD | LANE_HALF_RIGHT | LANE_GOOD, LANE_RIGHT | LANE_GOOD};
    assert(map_message(MAP_LIMIT, (const uint8_t *)"\x50", 1) && map_info()->limit == 80 && !map_message(MAP_LIMIT, NULL, 0));
    assert(map_message(MAP_LANES, lanes, sizeof lanes) && map_info()->lane_count == 5 && !map_message(MAP_LANES, lanes, MAP_LANES_MOST + 1));
    face_map_show(MAP_NEW, map_info());
    shot("map_lanes.ppm", d);
    // An exit, and a limit of three digits
    const char leave[] = "\x20\x03" "800 m\0" "US 101 South, San Jose\0" "12 min  4.8 mi  14:27\0" "429B";
    assert(map_message(MAP_LIMIT, (const uint8_t *)"\x71", 1) && map_message(MAP_LANES, NULL, 0) && map_message(MAP_TURN, (const uint8_t *)leave, sizeof leave));
    assert(!strcmp(map_info()->exit, "429B"));
    face_map_show(MAP_NEW, map_info());
    shot("map_exit.ppm", d);
    test_parts();
    const uint8_t more[] = {LANE_BACK, LANE_LEFT | LANE_RIGHT, LANE_HALF_LEFT, LANE_HALF_LEFT | LANE_AHEAD, LANE_HALF_RIGHT | LANE_GOOD, LANE_AHEAD | LANE_RIGHT | LANE_GOOD, LANE_AHEAD | LANE_GOOD};
    assert(map_message(MAP_LANES, more, sizeof more));
    face_map_show(MAP_NEW, map_info());
    shot("map_lanes2.ppm", d);
    d.v[CH_SPEED] = 96;
    d.link = LINK_LIVE;
    shot("map_fast.ppm", d);
    gauge_ui_note(NOTE_AREA, "Marina District", "San Francisco");
    shot("note_area.ppm", d);
    gauge_ui_note(NOTE_CALL, "Call", "A friend");
    gauge_ui_note(NOTE_MUSIC, "A song", "A band"); // the call stays
    shot("note_call.ppm", d);
    gauge_ui_note(NOTE_CALL, "", "");
    gauge_ui_note(NOTE_ARRIVED, "MISSION PASSED", "Van Ness Avenue");
    shot("note_arrived.ppm", d);
    run(8000);
    // Low fuel: once, and a tap asks for a gas station
    d.v[CH_FUEL] = 9;
    shot("note_fuel.ppm", d);
    tap(233, 128);
    assert(gas == 1);
    gauge_ui_update(&d);
    run(100);
    tap(233, 128); // now it reaches the map
    assert(gas == 1);
    gauge_ui_set_map_style(MAP_NIGHT);
    assert(map_message(MAP_LIMIT, (const uint8_t *)"\0", 1) && map_message(MAP_LANES, NULL, 0));
}

// The pixels of the red rim that a warning has
static int warned(gauge_data_t d)
{
    int red = 0;
    gauge_ui_update(&d);
    lv_refr_now(NULL);
    for (int y = 90; y < 165; y++) for (int x = 80; x < 386; x++) red += fb[y * N + x] == ((0xFF >> 3) << 11 | (0x3B >> 2) << 5 | 0x3B >> 3);
    return red;
}

static void test_warnings(gauge_data_t d)
{
    #define WARNED(d) (warned(d) > 400)
    const gauge_data_t good = d;
    gauge_ui_show(MAP_FACE);
    run(300);
    assert(!WARNED(d));
    // A hot engine: over a call, until a tap or until it is cooler. Once.
    gauge_ui_note(NOTE_CALL, "Call", "A friend");
    d.v[CH_COOLANT] = 114;
    assert(!WARNED(d));
    d.v[CH_COOLANT] = 118;
    assert(WARNED(d));
    shot("warn_hot.ppm", d);
    run(60000);
    assert(WARNED(d));
    d.v[CH_COOLANT] = 108;
    assert(WARNED(d));
    d.v[CH_COOLANT] = 104;
    assert(!WARNED(d));
    d.v[CH_COOLANT] = 115;
    assert(WARNED(d));
    tap(233, 128);
    assert(!WARNED(d) && gas == 1);
    d = good;
    assert(!WARNED(d));
    // Two tires: one after the other, each once
    d.v[CH_TIRE_FR] = 184, d.v[CH_TIRE_RL] = 170;
    assert(WARNED(d));
    shot("warn_tire.ppm", d);
    run(21000);
    assert(WARNED(d));
    shot("warn_tire2.ppm", d);
    run(21000);
    assert(!WARNED(d));
    d.v[CH_TIRE_FR] = d.v[CH_TIRE_RL] = NAN;
    assert(!WARNED(d));
    d.v[CH_TIRE_FR] = 184;
    assert(!WARNED(d));
    d = good;
    assert(!WARNED(d));
    gauge_ui_set_units(true);
    d.v[CH_TIRE_RR] = 184;
    assert(WARNED(d));
    shot("warn_tire_us.ppm", d);
    tap(233, 128);
    gauge_ui_set_units(false);
    d = good;
    // The starter is no low battery
    d.v[CH_VOLTS] = 9.6f;
    assert(!WARNED(d));
    run(10000);
    assert(!WARNED(d) && !WARNED(good));
    d.v[CH_VOLTS] = 11.6f;
    assert(!WARNED(d));
    run(29000);
    assert(!WARNED(d));
    run(2000);
    assert(WARNED(d));
    shot("warn_volts.ppm", d);
    tap(233, 128);
    assert(!WARNED(good));
    // Low fuel during a call comes after the call
    d = good;
    d.v[CH_FUEL] = 50;
    gauge_ui_update(&d);
    gauge_ui_note(NOTE_CALL, "Call", "A friend");
    d.v[CH_FUEL] = 9;
    gauge_ui_update(&d);
    gauge_ui_note(NOTE_CALL, "", "");
    gauge_ui_update(&d);
    tap(233, 128);
    assert(gas == 2);
    gauge_ui_update(&good);
    // No adapter: no warning
    d.link = LINK_SCANNING, d.v[CH_COOLANT] = 130;
    assert(!WARNED(d));
    gauge_ui_update(&good);
    puts("warnings: all checks passed");
}

// 4 times faster at 9 km/h: on the map as far as with 36 km/h, but the number is still 9. Paused: it stays
static void test_replay(void)
{
    static uint16_t shot_of[4][N * N];
    const int kmh[] = {9, 36, 9, 0}, pace[] = {4, 1, 0, 1};
    for (int k = 0; k < 4; k++) {
        send_replay(37.7000, -122.4000, 0, 0, 1); // far away, so that the next one is a jump
        for (int i = 0; i < 1200; i++) map_begin(1 / 30.0f); // until the scale stands
        send_replay(37.799690, -122.442805, 350.8, kmh[k], pace[k]);
        assert(fabsf(map_info()->speed - kmh[k]) < 0.05f);
        for (int i = 0; i < 24; i++) map_begin(1 / 30.0f);
        paint_all(shot_of[k]);
    }
    assert(!memcmp(shot_of[0], shot_of[1], sizeof shot_of[0]) && !memcmp(shot_of[2], shot_of[3], sizeof shot_of[0]));
    assert(memcmp(shot_of[0], shot_of[2], sizeof shot_of[0]));
    puts("replay: all checks passed");
}

static void test_route(gauge_data_t d, uint16_t *pixels)
{
    static uint16_t without[N * N];
    uint8_t data[sizeof piece / 2 + 1];
    const size_t size = sizeof piece / 2;
    for (size_t i = 0; i < size; i++) assert(sscanf(piece + 2 * i, "%2hhx", &data[i]) == 1);
    send_position(37.799690, -122.442805, 350.8, 40);
    assert(draw_map(pixels));
    memcpy(without, pixels, sizeof without);
    assert(map_message(MAP_ROUTE, data, size) && draw_map(pixels));
    int on = 0, ahead = 0, behind = 0; // the driven part is not there
    for (int i = 0; i < N * N; i++) if (pixels[i] == ((0xFF >> 2) << 5 | 0xFF >> 3)) on++, ahead += i / N < 240 && abs(i % N - N / 2) < 40, behind += i / N > 300;
    printf("route: %d pixels, %d ahead, %d behind\n", on, ahead, behind);
    assert(on > 1500 && ahead > 800 && behind == 0);
    face_map_show(MAP_NEW, map_info());
    lv_obj_invalidate(lv_screen_active());
    send_arrow();
    const char turn[] = "\x78\x00" "400 ft\0" "Van Ness Avenue\0" "12 min  4.8 mi  14:27";
    assert(map_message(MAP_TURN, (const uint8_t *)turn, sizeof turn) && draw_map(pixels));
    face_map_show(MAP_NEW, map_info());
    run(50);
    shot("map_route.ppm", d);
    test_signs(d);
    face_map_show(MAP_NEW, map_info());
    assert(map_message(MAP_TURN, NULL, 0));
    // Broken input: no route, and no bad reads
    assert(!map_message(MAP_ROUTE, data, 9) && !map_message(MAP_ROUTE, (const uint8_t *)"\0\0\0\0\0\0\0\0\xff\xff\xff\xff\x0f\x00", 14));
    for (int i = 0; i < 400; i++) {
        uint8_t bad[sizeof data];
        memcpy(bad, data, size);
        for (int k = 0; k < i % 7; k++) bad[rand() % size] = rand();
        map_message(MAP_ROUTE, bad, rand() % size);
        draw_map(pixels);
    }
    assert(map_message(MAP_ROUTE, data, size) && map_message(MAP_ROUTE, NULL, 0) && draw_map(pixels) && !memcmp(pixels, without, sizeof without));
}

static void test_colors(gauge_data_t d, uint16_t *pixels)
{
    // The Forest theme of the phone
    static const uint32_t forest[MAP_COLORS_COUNT] = {0x0f1f18, 0x07110c, 0xffffff, 0x3fae6a, 0xf4d35e, 0x2c4a3a, 0xffa5ff, 0x23552f, 0x2b7f86, 0x1f3a2c, 0x2b7f86, 0x3c5a48,
        0x2c4a3a, 0x3a5f48, 0x4c7a58, 0x6a9a62, 0x94b866, 0xd8b850, 0xd8b850, 0xf4d35e};
    uint8_t data[MAP_COLORS_COUNT * 3 + 1] = {0};
    for (int i = 0; i < MAP_COLORS_COUNT; i++) data[3 * i] = forest[i] >> 16, data[3 * i + 1] = forest[i] >> 8, data[3 * i + 2] = forest[i];
    assert(!map_message(MAP_COLORS, data, sizeof data - 1) && !map_colors()->set);
    gauge_ui_set_map_style(MAP_PHONE);
    assert(map_style == MAP_NIGHT); // the phone has not sent any
    assert(map_message(MAP_COLORS, data, sizeof data) && map_colors()->set && !map_colors()->light);
    gauge_ui_set_map_style(MAP_PHONE);
    assert(map_style == MAP_PHONE && draw_map(pixels) && !strcmp(map_style_name(map_phone_style()), "Forest"));
    int ground = 0;
    for (int i = 0; i < N * N; i++) ground += pixels[i] == ((0x0f >> 3) << 11 | (0x1f >> 2) << 5 | 0x18 >> 3);
    assert(ground > 10000);
    data[0] = 0xff; // another ground: a new picture
    assert(map_message(MAP_COLORS, data, sizeof data) && draw_map(pixels) && map_phone_style() == MAP_PHONE);
    data[0] = 0x0f;
    assert(map_message(MAP_COLORS, data, sizeof data) && draw_map(pixels));
    face_map_show(MAP_NEW, map_info());
    lv_obj_invalidate(lv_screen_active());
    run(50);
    shot("map_phone.ppm", d);
    tap(233, 233);
    // A tap takes the next theme, and after the last one the first
    gauge_ui_set_map_style(MAP_NIGHT);
    for (int i = 1; i <= MAP_PHONE; i++) {
        tap(233, 233);
        assert(map_style == i % MAP_PHONE && map_style_name(map_style)[0] && draw_map(pixels));
    }
    gauge_ui_set_map_style(MAP_NIGHT);
}

// The Mustang instead of the arrow: a new picture at once, which differs only around the car
static void test_car(gauge_data_t d, uint16_t *pixels)
{
    static uint16_t arrow[N * N];
    assert(draw_map(pixels) && map_car() == CAR_ARROW);
    memcpy(arrow, pixels, sizeof arrow);
    assert(!map_message(MAP_CAR, NULL, 0) && !map_message(MAP_CAR, (const uint8_t[]){CARS}, 1) && map_car() == CAR_ARROW);
    for (int s = MAP_NIGHT; s <= MAP_DAY; s++) {
        gauge_ui_set_map_style(s);
        assert(map_message(MAP_CAR, (const uint8_t[]){CAR_MUSTANG}, 1) && map_car() == CAR_MUSTANG && draw_map(pixels));
        face_map_show(MAP_NEW, map_info());
        lv_obj_invalidate(lv_screen_active());
        run(50);
        char path[24];
        snprintf(path, sizeof path, "map_car%d.ppm", s);
        shot(path, d);
    }
    gauge_ui_set_map_style(MAP_NIGHT);
    assert(draw_map(pixels));
    int differ = 0;
    for (int i = 0; i < N * N; i++)
        if (pixels[i] != arrow[i]) differ++, assert(abs(i % N - N / 2) <= 24 && abs(i / N - 276) <= 32);
    printf("car: %d pixels differ\n", differ);
    assert(differ > 800);
    assert(map_message(MAP_CAR, (const uint8_t[]){CAR_ARROW}, 1) && draw_map(pixels) && !memcmp(pixels, arrow, sizeof arrow));
}

static void test_map(gauge_data_t d)
{
    static uint16_t two[2][N * N], *pixels = two[0];
    static uint8_t data[MAP_MAX_MESSAGE];
    size_t size = 0;
    char path[64];
    if (!raster) raster = raster_new();
    gauge_ui_show(MAP_FACE);
    face_map_show(MAP_NOTHING, map_info());
    run(50);
    shot("map_none.ppm", d);
    for (int x = 2618; x <= 2621; x++)
        for (int y = 6330; y <= 6332; y++) {
            snprintf(path, sizeof path, "../demo/%d-%d.tile", x, y);
            FILE *f = fopen(path, "rb");
            if (!f) continue;
            size = fread(data, 1, sizeof data, f);
            fclose(f);
            send_position(37.8022, -122.4486, 80, 40);
            assert(map_message(MAP_TILE, data, size));
        }
    // Broken input: cut short, and with changed bytes. The sanitizer build finds bad reads.
    uint8_t type_sizes[] = {0, 1, 13, 16};
    for (int i = 0; i < 4; i++) assert(!map_message(MAP_POSITION, data, type_sizes[i]));
    srand(1);
    for (int i = 0; i < 400; i++) {
        static uint8_t bad[MAP_MAX_MESSAGE];
        size_t n = i % 2 ? size : (size_t)rand() % size;
        memcpy(bad, data, n);
        for (int k = 0; k < i % 7 && n > 4; k++) bad[4 + rand() % (n - 4)] = rand();
        bad[0] = bad[1] = 0; // far away, so that the real tiles stay
        map_message(MAP_TILE, bad, n);
    }
    send_position(37.8022, -122.4486, 80, 40);
    for (int i = 0; i < 4; i++) draw_map(pixels);
    test_flat();
    test_wide(pixels, "city");

    // 1 s at 40 km/h towards the east, then the next fix: smooth, without a jump
    assert(map_message(MAP_ROAD, (const uint8_t *)"Chestnut Street", 15));
    const char *const names[] = {"night", "vice", "day"};
    for (int s = 0; s <= MAP_DAY; s++) {
        assert(map_style == s);
        pixels = two[0]; // as on the board: a new picture has another address
        assert(draw_map(pixels));
        face_map_show(MAP_NEW, map_info());
        run(50);
        snprintf(path, sizeof path, "map_%s_road.ppm", names[s]);
        shot(path, d);
        send_arrow();
        const char turn[] = "\x78\x00" "400 ft\0" "Van Ness Avenue\0" "12 min  4.8 mi  14:27";
        assert(map_message(MAP_TURN, (const uint8_t *)turn, sizeof turn));
        pixels = two[1];
        assert(draw_map(pixels));
        face_map_show(MAP_NEW, map_info());
        run(50);
        snprintf(path, sizeof path, "map_%s.ppm", names[s]);
        shot(path, d);
        assert(map_message(MAP_TURN, NULL, 0) && map_info()->turn_meters < 0);
        tap(233, 233); // the next style
    }
    gauge_ui_set_map_style(MAP_NIGHT);
    assert(gauge_ui_face() == MAP_FACE);
    // Without the phone: the last real position, not that of a demo drive
    // The home: at the rim while it is far, then on the map; the phone can take it away again
    static uint16_t without[N * N];
    assert(draw_map(pixels));
    memcpy(without, pixels, sizeof without);
    const int32_t hx = (-122.4358 + 180) / 360 * (1 << 26) * 16, hy = 100 << 20;
    const uint8_t far_home[8] = {hx, hx >> 8, hx >> 16, hx >> 24, hy, hy >> 8, hy >> 16, hy >> 24};
    assert(!map_message(MAP_HOME, far_home, 7) && !map_home().set);
    assert(map_message(MAP_HOME, far_home, 8) && map_home().set && draw_map(pixels));
    int changed = 0, inside = 0;
    for (int i = 0; i < N * N; i++)
        if (pixels[i] != without[i]) changed++, inside += hypotf(i % N - N / 2, i / N - N / 2) < 190;
    assert(changed > 400 && changed < 800 && inside == 0);
    face_map_show(MAP_NEW, map_info());
    lv_obj_invalidate(lv_screen_active());
    shot("map_home.ppm", d);
    assert(map_message(MAP_HOME, NULL, 0) && draw_map(pixels) && !memcmp(pixels, without, sizeof without));

    test_route(d, pixels);
    test_colors(d, pixels);
    test_car(d, pixels);
    map_place_t place, after;
    assert(map_last(&place));
    uint8_t demo[15] = {[2] = 1, [6] = 1, [12] = 100, [14] = 1};
    assert(map_message(MAP_POSITION, demo, sizeof demo) && map_last(&after) && after.x == place.x && after.y == place.y);
    pixels = two[0];
    map_reset();
    assert(draw_map(pixels) && isnan(map_info()->speed) && !strcmp(map_info()->road, "Last location"));
    face_map_show(MAP_NEW, map_info());
    run(50);
    shot("map_last.ppm", (gauge_data_t){.link = LINK_SCANNING, .hour = -1, .v = {[CH_SPEED] = NAN}});
    test_wide_drive();
    test_replay();
    puts("map: all checks passed");
}

// Maps on the SD card. make_test_map.py wrote them: "west" and "east" share tile 4100, 6600.
static void card_position(double x, double y)
{
    int32_t v[2] = {(int32_t)(x * 4096 * 16), (int32_t)(y * 4096 * 16)};
    uint8_t p[14] = {0};
    memcpy(p, v, 8);
    p[12] = 5000 & 255, p[13] = 5000 >> 8;
    assert(map_message(MAP_POSITION, p, sizeof p));
}

static bool take_tile(int x, int y)
{
    int wx, wy;
    size_t tile, names;
    if (!map_wanted(&wx, &wy) || wx != x || wy != y) return false;
    uint8_t *data = card_read(x, y, &tile, &names);
    bool ok = data && map_add(data, tile, names);
    free(data);
    return ok;
}

static void test_card(void)
{
    int x, y;
    size_t tile, names;
    assert(card_open("no-such-folder") == 0 && !card_has(4100, 6600));
    assert(card_open("testmaps") == 2); // and damaged.pmtiles, notes.txt
    assert(card_has(4099, 6600) && card_has(4100, 6600) && card_has(4101, 6600) && !card_has(4102, 6600) && !card_has(4100, 6601));
    assert(!card_has(0, 0) && !card_has(-1, -1) && !card_has(16384, 16384));
    map_reset();
    assert(!map_wanted(&x, &y)); // no position yet
    card_position(4100.5, 6600.504);
    assert(take_tile(4100, 6600) && !map_wanted(&x, &y));
    card_position(4100.5, 6600.504); // 8 m from the road of the west map
    assert(!strcmp(map_info()->road, "Main Street"));
    static uint16_t pixels[N * N];
    if (!raster) raster = raster_new();
    assert(draw_map(pixels));
    int bank = 0, cafe = 0, tesla = 0, charge = 0;
    for (int i = 0; i < N * N; i++) bank += pixels[i] == blip_colors[BLIP_BANK], cafe += pixels[i] == blip_colors[BLIP_CAFE],
        tesla += pixels[i] == blip_colors[BLIP_TESLA], charge += pixels[i] == blip_colors[BLIP_CHARGE];
    assert(bank > 150 && bank < 500 && cafe == 0 && tesla > 150 && tesla < 500 && charge > 150); // one marker each
    card_position(4100.5, 6600.252); // near the road of the east map; the accents are gone
    assert(!strcmp(map_info()->road, "Cafe Road"));
    card_position(4100.5, 6600.4);
    assert(!strcmp(map_info()->road, ""));
    uint8_t *shared = card_read(4100, 6600, &tile, &names);
    int mains = 0;
    for (size_t i = tile; i + 11 < tile + names; i++) mains += !memcmp(shared + i, "Main Street", 11);
    assert(mains == 1); // both maps have it
    free(shared);
    for (int i = 0; i < 3; i++) assert(card_has(4101, 6600) && !card_read(4101, 6600, &tile, &names));
    assert(!card_has(4101, 6600) && card_has(4100, 6600)); // a damaged tile: the phone sends it
    card_close();
    assert(!card_has(4100, 6600) && !card_read(4100, 6600, &tile, &names));
    map_reset();
    puts("card: all checks passed");
}

// The faces draw only what has changed. The result must be the same as a new picture of the whole screen.
static void test_redraw(gauge_data_t d)
{
    static uint16_t before[N * N];
    for (int face = 0; face <= LAST; face++) {
        if (face == MAP_FACE) continue;
        gauge_ui_show(face);
        for (int i = 0; i < 90; i++) {
            const float wave = 0.5f + 0.5f * sinf(i * 0.23f + face);
            d.v[CH_RPM] = 700 + 7200 * wave, d.v[CH_SPEED] = 220 * wave, d.v[CH_BOOST] = -80 + 260 * wave, d.v[CH_THROTTLE] = 100 * wave;
            d.v[CH_FUEL] = 100 - i, d.v[CH_COOLANT] = 60 + i, d.v[CH_GEAR] = i % 10;
            d.g_right = d.felt_right = wave - 0.5f, d.g_forward = 0.5f - wave;
            d.limit = i / 20 % 2 ? 90 : 0;
            gauge_ui_set_units(i / 30 == 1);
            gauge_ui_update(&d);
            lv_refr_now(NULL);
            if (i % 9) continue;
            memcpy(before, fb, sizeof fb);
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(NULL);
            int wrong = 0;
            // LVGL rounds the smooth edge of the needle differently at the border of an area: up to 3 of 63 steps, 2 pixels wide.
            for (int k = 0; k < N * N; k++) wrong += abs((before[k] >> 5 & 63) - (fb[k] >> 5 & 63)) > 3 || abs((before[k] >> 11) - (fb[k] >> 11)) > 2 || abs((before[k] & 31) - (fb[k] & 31)) > 2;
            if (wrong) printf("face %d, step %d: %d pixels are old\n", face, i, wrong);
            assert(!wrong);
        }
    }
    gauge_ui_set_units(false);
    puts("redraw: all checks passed");
}

static uint16_t pixel(int x, int y) { return fb[y * N + x]; }
static bool blue(uint16_t p) { return (p & 31) > 20 && p >> 11 < 16; }
static bool reddish(uint16_t p) { return p >> 11 > 15 && (p & 31) < 12; }

// The first row of the water in a column
static int surface(int x)
{
    int y = 60;
    while (y < N && !blue(pixel(x, y))) y++;
    return y;
}

static void pour(gauge_data_t d, int ms)
{
    for (; ms > 0; ms -= 33) gauge_ui_update(&d), run(33);
    lv_refr_now(NULL);
}

// Above the water, of each fourth column
static int white_of_eyes(void)
{
    int n = 0;
    for (int y = 130; y < 240; y++) for (int x = 100; x < 366; x += 4) n += pixel(x, y) == 0xFFFF;
    return n;
}

// The water: its height, its slope, how it swings, the red above the limit, and the eyes of a parked car
static void test_water(gauge_data_t d)
{
    gauge_ui_show(17);
    d.link = LINK_LIVE, d.g_right = d.g_forward = 0, d.limit = 0, d.lever = 'D', d.hour = -1;
    d.v[CH_SPEED] = 0;
    pour(d, 6000);
    assert(abs(surface(60) - 340) < 10 && abs(surface(400) - 340) < 10);
    d.v[CH_SPEED] = 100;
    pour(d, 6000);
    const int left = surface(60), right = surface(400);
    assert(abs(left - 180) < 14 && abs(right - 180) < 14);

    // A bend to the right: the water goes to the left, too far at first, and comes to rest across what the sensor feels
    d.felt_right = d.g_right = 0.4f;
    int most = 0;
    for (int ms = 0; ms < 8000; ms += 33) {
        pour(d, 33);
        const int slope = surface(400) - surface(60);
        if (slope > most) most = slope;
    }
    const int slope = surface(400) - surface(60);
    assert(abs(slope - 136) < 14 && most > slope + 25); // 0.4 of 340 pixels
    shot("water_bend.ppm", d);

    // Upside down or flat it must not break
    d.felt_right = 0, d.felt_up = -1, pour(d, 2000);
    d.felt_up = 0, pour(d, 8000);
    assert(abs(surface(60) - surface(400)) < 14);
    d.felt_up = 1;

    // 100 of 90 km/h, then 92 of 90: that is within the 3 km/h
    d.limit = 90, pour(d, 3000);
    for (int y = 70; y < 460; y += 5) assert(reddish(pixel(100, y)));
    shot("water_fast.ppm", d);
    d.v[CH_SPEED] = 92, pour(d, 6000);
    assert(blue(pixel(60, 400)) && pixel(60, 150) == 0);

    // Eyes: with the lever in P after 3 s; without the lever only after 30 s; never at a light in D
    d.v[CH_SPEED] = 0, d.limit = 0;
    d.lever = 'D', pour(d, 40000);
    assert(abs(surface(60) - 340) < 10);
    d.lever = 'P', pour(d, 8000);
    assert(abs(surface(60) - 236) < 14);
    shot("water_eyes.ppm", d);
    int open = 0, closed = 0;
    for (int ms = 0; ms < 20000; ms += 33) {
        pour(d, 33);
        if (white_of_eyes() > 60) open++; else closed++;
    }
    assert(open > 500 && closed > 8 && closed < 60); // it blinks
    pour(d, 40000);
    for (int ms = 0; ms < 5000; ms += 33) pour(d, 33), assert(white_of_eyes() == 0); // asleep
    shot("water_sleep.ppm", d);
    d.felt_up = 0.85f, pour(d, 66), d.felt_up = 1, pour(d, 700); // a door closes
    assert(white_of_eyes() > 200);
    shot("water_awake.ppm", d);
    d.lever = 0, d.v[CH_SPEED] = 1, pour(d, 5000);
    d.v[CH_SPEED] = 0, pour(d, 20000);
    assert(abs(surface(60) - 340) < 10);
    pour(d, 16000);
    assert(abs(surface(60) - 236) < 14);

    // The fuel: dark on the water, and white on red below 12 %
    d.v[CH_FUEL] = 13, pour(d, 1000);
    assert(blue(pixel(233, 366 + 1)) && !reddish(pixel(180, 384)));
    d.v[CH_FUEL] = 11, pour(d, 1000);
    int plate = 0;
    for (int x = 150; x < 320; x++) plate += reddish(pixel(x, 368));
    assert(plate > 60 && plate < 160);
    d.v[CH_FUEL] = 64, pour(d, 25000); // until the note is gone
    puts("water: all checks passed");
}

// The ring of metal: silver, green while the engine brakes, red above the limit. The dial: the tires when the car stands
static void test_ring_and_dial(gauge_data_t d)
{
    gauge_ui_show(18);
    d.lever = 'D', d.limit = 0, d.v[CH_SPEED] = 60, d.v[CH_BOOST] = 20;
    const int x = 233, y = 24; // a bright place of the ring
    pour(d, 2000);
    uint16_t p = pixel(x, y);
    assert(abs((p >> 11) - (p & 31)) < 5 && (p & 31) > 12);
    d.v[CH_BOOST] = -75, pour(d, 2000), p = pixel(x, y);
    assert((p >> 6 & 31) > (p >> 11) + 5);
    d.limit = 50, pour(d, 2000), p = pixel(x, y);
    assert((p >> 11) > (p >> 6 & 31) + 5);
    d.v[CH_SPEED] = 0, d.limit = 0, d.v[CH_BOOST] = -62, pour(d, 2000), p = pixel(x, y); // the vacuum at idle is not enough
    assert(abs((p >> 11) - (p & 31)) < 5);

    static uint16_t speed[N * N];
    gauge_ui_show(19);
    d.v[CH_SPEED] = 60, pour(d, 3000), memcpy(speed, fb, sizeof fb);
    d.v[CH_SPEED] = 0, pour(d, 1000);
    const uint16_t zero = pixel(233, 185); // no line between the tires yet
    pour(d, 2000);
    assert(zero != pixel(233, 185) && pixel(233, 185) < 0x4208);
    shot("dial_tires.ppm", d);
    d.v[CH_TIRE_FL] = 150, pour(d, 100);
    shot("dial_low_tire.ppm", d);
    int red = 0;
    for (int i = 0; i < N * N; i++) red += reddish(fb[i]);
    assert(red > 100);
    d.v[CH_TIRE_FL] = 238, d.v[CH_SPEED] = 60, pour(d, 25000); // until the note about the tire is gone
    for (int k = 0; k < N * N; k++) assert(hypot(k % N - 233, k / N - 233) > 95 || speed[k] == fb[k]); // the needle may rest a little beside its old place
    puts("ring and dial: all checks passed");
}

// Pictures for the README: reads commands from the standard input and writes each picture as RGB. See tools/make_showcase.py.
static void stream(gauge_data_t d)
{
    static char line[4400];
    int a, b, c, at;
    float v;
    lv_indev_t *indev = lv_indev_create();
    lv_tick_set_cb(tick);
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_finger);
    raster = raster_new();
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "D %d %n", &a, &at) == 1) { // a message of the phone, as over USB
            uint8_t data[2100];
            size_t n = 0;
            for (const char *p = line + at; n < sizeof data && sscanf(p, "%2hhx", &data[n]) == 1; p += 2) n++;
            map_message(a, data, n);
        } else if (line[0] == 'L') { // a map tile
            static uint8_t tile[MAP_MAX_MESSAGE];
            line[strcspn(line, "\n")] = 0;
            FILE *f = fopen(line + 2, "rb");
            if (!f || !map_message(MAP_TILE, tile, fread(tile, 1, sizeof tile, f))) exit(1);
            fclose(f);
        } else if (sscanf(line, "V %d %f", &a, &v) == 2 && a >= 0 && a < CH_COUNT) {
            d.v[a] = v;
        } else if (sscanf(line, "G %f %f", &d.g_right, &d.g_forward) == 2) {
            d.felt_right = d.g_right;
        } else if (sscanf(line, "H %f %f", &d.felt_right, &d.felt_up) == 2) { // the gauge in a hand
        } else if (sscanf(line, "I %d", &d.limit) == 1) {
        } else if (line[0] == 'J') { // the lever: P, R, N, D or nothing
            d.lever = line[2];
        } else if (sscanf(line, "C %d %d %d", &a, &b, &c) == 3) {
            d.hour = a, d.minute = b, d.second = c;
        } else if (sscanf(line, "F %d", &a) == 1) {
            gauge_ui_show(a);
        } else if (sscanf(line, "M %d", &a) == 1) {
            gauge_ui_set_map_style(a);
        } else if (sscanf(line, "T %d %d %d", &a, &b, &c) == 3) { // finger: down, x, y
            down = a, finger = (lv_point_t){b, c};
        } else if (sscanf(line, "P %d", &a) == 1) { // go on by some milliseconds, then a picture
            if (gauge_ui_map_visible()) {
                face_map_show(map_begin(a / 1000.0f), map_info());
            }
            gauge_ui_update(&d);
            run(a);
            lv_refr_now(NULL);
            for (int i = 0; i < N * N; i++) {
                const uint16_t p = fb[i];
                putchar((p >> 11) * 255 / 31), putchar((p >> 5 & 63) * 255 / 63), putchar((p & 31) * 255 / 31);
            }
        }
    }
}

int main(int count, char **arguments)
{
    (void)arguments;
    lv_init();
    map_reserve();
    lv_display_t *d = lv_display_create(N, N);
    static _Alignas(64) uint8_t strips[2][N * 24 * 2]; // as on the board
    lv_display_set_buffers(d, strips[0], NULL, sizeof strips[0], LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);
    rotate_init(d, strips[1]);

    // Two states of each face: typical driving, and no data.
    const gauge_data_t live = {.link = LINK_LIVE, .g_right = -0.62f, .g_forward = 0.35f, .felt_up = 1, .hour = 14, .minute = 15, .second = 42,
        .v = {[CH_SPEED] = 108, [CH_RPM] = 6240, [CH_BOOST] = 138, [CH_COOLANT] = 91, [CH_VOLTS] = 14.1f, [CH_GEAR] = 5,
              [CH_FUEL] = 64, [CH_INTAKE] = 40, [CH_TIMING] = 12.5f, [CH_THROTTLE] = 87, [CH_AIRFLOW] = 128.4f, [CH_TRANS] = 84,
              [CH_TIRE_FL] = 238, [CH_TIRE_FR] = 236, [CH_TIRE_RL] = 231, [CH_TIRE_RR] = 234}};
    gauge_data_t none = {.link = LINK_SCANNING, .felt_up = 1, .hour = -1};
    for (int i = 0; i < CH_COUNT; i++) none.v[i] = NAN;

    gauge_ui_create(0, false, 0);
    gauge_ui_set_map_style(MAP_NIGHT);
    if (count > 1) {
        stream(live);
        return 0;
    }
    for (int face = 0; face == gauge_ui_face(); face++) {
        char path[32];
        for (int i = 0; i < 60; i++) gauge_ui_update(&live); // the needles come to rest
        snprintf(path, sizeof path, "face%d_live.ppm", face);
        shot(path, live);
        snprintf(path, sizeof path, "face%d_none.ppm", face);
        shot(path, none);
        gauge_ui_set_units(true);
        snprintf(path, sizeof path, "face%d_us.ppm", face);
        shot(path, live);
        gauge_ui_set_units(false);
        gauge_ui_show(face + 1);
    }

    lv_screen_load(lv_obj_create(NULL));
    test_touch(&live);
    test_slide(&live);
    test_redraw(live);
    test_water(live);
    test_ring_and_dial(live);
    test_card();
    test_rotation(live);
    test_buttons(&live);
    test_map(live);
    test_warnings(live);
    test_demo(&none);
    test_phones(&live);
    gauge_ui_open(PAGE_SETTINGS);
    run(600);
    shot("page_settings.ppm", live);
    gauge_ui_open(PAGE_BLUETOOTH);
    app_pair(&nearby[0]);
    run(600);
    shot("page_bluetooth.ppm", live);
}
