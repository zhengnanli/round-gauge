#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ble_link.h"
#include "button.h"
#include "card.h"
#include "bsp/esp-bsp.h"
#include "demo.h"
#include "display.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "gauge.h"
#include "nvs_flash.h"
#include "obd.h"
#include "phone_link.h"
#include "raster.h"
#include "sensors.h"
#include "trip.h"

#define ECU_RETRY_MS 15000 // with the ignition off, leave the adapter alone between tries

static const char *TAG = "gauge";
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static gauge_data_t shared = {.hour = -1};
#define BOOT_BUTTON GPIO_NUM_0 // low while pressed
static nvs_handle_t settings;

// The OBD task owns the link state and the channels.
static void publish(const gauge_data_t *d)
{
    static int64_t since;
    static int count;
    taskENTER_CRITICAL(&lock);
    shared.link = d->link;
    shared.lever = d->lever;
    memcpy(shared.v, d->v, sizeof shared.v);
    taskEXIT_CRITICAL(&lock);

    int64_t now = esp_timer_get_time();
    count++;
    if (now - since > 5000000) {
        ESP_LOGI(TAG, "face %d, link %d, %.1f readings/s, internal heap %u, largest block %u, external heap %u", gauge_ui_face(), d->link,
                 count * 1e6 / (now - since), heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
        since = now;
        count = 0;
    }
}

static bool by_phone; // the phone knows what is changing (LVGL lock)
static volatile bool demo_wanted; // any task may change it, and redraw() begins and ends the demo

// The demo changes what the faces show, not the data of the car: the log, the best times and the phone do not get its values.
static bool show_demo(gauge_data_t *d)
{
    static bool on;
    static int theme;
    if (on != demo_wanted) {
        on = !on;
        if (on) theme = gauge_ui_map_style();
        gauge_ui_demo(on);
        if (on) {
            demo_begin();
        } else {
            by_phone = true; // it knows the theme
            gauge_ui_set_map_style(theme);
            by_phone = false;
            phone_link_inject(MAP_ZOOM, (const uint8_t[]){0, 0}, 2);
            phone_link_inject(0, NULL, 0); // the map goes back to the real place
            phone_link_send((const uint8_t[]){5, 0}, 2);
        }
    }
    if (on) demo_tick(d);
    return on;
}

static void redraw(lv_timer_t *t)
{
    taskENTER_CRITICAL(&lock);
    gauge_data_t d = shared;
    taskEXIT_CRITICAL(&lock);
    const bool demo = show_demo(&d);
    gauge_ui_update(&d);

    // Remember the face and the brightness once they have stayed for 3 s.
    static int32_t last[2], saved[2] = {-1, -1};
    static uint32_t changed;
    const int32_t values[2] = {demo ? last[0] : gauge_ui_face(), gauge_ui_brightness()};
    if (memcmp(values, last, sizeof last) != 0) memcpy(last, values, sizeof last), changed = lv_tick_get();
    if (memcmp(values, saved, sizeof saved) != 0 && lv_tick_elaps(changed) > 3000) {
        nvs_set_i32(settings, "face", values[0]);
        nvs_set_u8(settings, "brightness", values[1]);
        nvs_commit(settings);
        memcpy(saved, values, sizeof saved);
    }
}

// Bluetooth choices, shared by the user interface and the OBD task.
#define MAX_DEVICES 12
#define DISCOVER_MS 30000
static SemaphoreHandle_t devices_lock;
static device_t devices[MAX_DEVICES], paired;
static int device_count;
static bool have_paired;
static volatile bool discovering, interrupt; // interrupt: the OBD task must look at the choices again

void app_zero_g(void) { sensors_zero_g(); }

void app_units_changed(bool us)
{
    nvs_set_u8(settings, "us_units", us);
    nvs_commit(settings);
    if (!by_phone) phone_link_send((const uint8_t[]){3, us}, 2);
}

void app_rotation_changed(int rotation)
{
    nvs_set_u8(settings, "rotation", rotation);
    nvs_commit(settings);
}

void app_turned(int quarters) { sensors_set_rotation(quarters); }

void app_scan(bool on)
{
    if (on == discovering) return;
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    if (on) device_count = 0;
    xSemaphoreGive(devices_lock);
    discovering = on;
    interrupt = true;
}

bool app_scanning(void) { return discovering; }

int app_devices(device_t *out, int max)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    int n = device_count < max ? device_count : max;
    memcpy(out, devices, n * sizeof *out);
    xSemaphoreGive(devices_lock);
    return n;
}

bool app_paired(device_t *out)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    *out = paired;
    bool have = have_paired;
    xSemaphoreGive(devices_lock);
    return have;
}

static void choose(const device_t *d)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    have_paired = d != NULL;
    if (d) paired = *d;
    xSemaphoreGive(devices_lock);
    if (d) nvs_set_blob(settings, "adapter", d, sizeof *d);
    else nvs_erase_key(settings, "adapter");
    nvs_commit(settings);
    discovering = false;
    interrupt = true;
}

void app_pair(const device_t *d) { choose(d); }
void app_forget(void) { choose(NULL); }

void app_phones(pairing_t *out) { phone_link_pairing(out); }
void app_phones_page(bool open) { phone_link_page(open); }
void app_phone_answer(bool yes) { phone_link_answer(yes); }
void app_phone_unpair(int i) { phone_link_unpair(i); }

void app_map_style_changed(int style)
{
    if (demo_wanted) return; // the driver keeps the theme
    nvs_set_u8(settings, "map_style", style);
    nvs_commit(settings);
    const char *name = map_style_name(style);
    char out[32];
    if (!by_phone && name[0]) phone_link_send((const uint8_t *)out, snprintf(out, sizeof out, "\4%s", name));
}

void app_reconnect(void)
{
    discovering = false;
    interrupt = true;
}

// Called under the display lock: a panel command during a redraw can take the
// completion that the drawing task waits for.
void app_brightness_changed(int percent)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(bsp_display_brightness_set(percent));
}

static void on_seen(const device_t *d)
{
    xSemaphoreTake(devices_lock, portMAX_DELAY);
    int i = 0;
    while (i < device_count && memcmp(devices[i].addr, d->addr, sizeof d->addr) != 0) i++;
    if (i < device_count) {
        bool obd = devices[i].obd || d->obd; // the advert and the scan response differ
        devices[i] = *d;
        devices[i].obd = obd;
    } else if (i < MAX_DEVICES) {
        devices[device_count++] = *d;
    } else if (d->obd) {
        // Full: an adapter takes the place of the last other device.
        while (--i >= 0 && devices[i].obd) {}
        if (i >= 0) devices[i] = *d;
    }
    xSemaphoreGive(devices_lock);
}

static void wait_unless_interrupted(int ms)
{
    for (; ms > 0 && !interrupt; ms -= 100) vTaskDelay(pdMS_TO_TICKS(100));
}

// Owns map.c: takes the phone's messages, and draws while the map shows.
// Reads the SD card, so that the drawing does not wait for it.
typedef struct { int x, y; uint8_t *data; size_t tile, names; char *request; } card_tile_t; // data NULL: could not be read. request: for trip_request()
static QueueHandle_t card_wanted, card_done;

static void put_line(const char *line)
{
    puts(line);
    vTaskDelay(pdMS_TO_TICKS(4)); // USB drops what the computer has not read
}

// It also writes the log of the drive. All work with the card is here.
static void card_task(void *arg)
{
    int64_t start = esp_timer_get_time();
    int maps = card_mount() ? card_open("/sd") : 0;
    ESP_LOGI(TAG, "log of the drives: %s", trip_open("/sd") ? "on" : "off");
    TickType_t row = xTaskGetTickCount();
    ESP_LOGI(TAG, "%d maps on the SD card, read in %d ms", maps, (int)((esp_timer_get_time() - start) / 1000));
    for (;;) {
        card_tile_t t;
        const TickType_t now = xTaskGetTickCount(), every = pdMS_TO_TICKS(TRIP_ROW_MS);
        if (now - row >= every) {
            row = now - row < 2 * every ? row + every : now;
            taskENTER_CRITICAL(&lock);
            const gauge_data_t d = shared;
            taskEXIT_CRITICAL(&lock);
            trip_tick(&d, esp_timer_get_time() / 1000);
            continue;
        }
        if (!xQueueReceive(card_wanted, &t, every - (now - row))) continue;
        if (t.request) {
            trip_request(t.request, put_line);
            free(t.request);
            continue;
        }
        start = esp_timer_get_time();
        t.data = card_read(t.x, t.y, &t.tile, &t.names);
        ESP_LOGI(TAG, "map: tile from the card, %u bytes in %d ms", t.data ? (unsigned)t.tile : 0, (int)((esp_timer_get_time() - start) / 1000));
        if (!t.data) vTaskDelay(pdMS_TO_TICKS(300)); // it is tried again
        xQueueSend(card_done, &t, portMAX_DELAY);
    }
}

static void take_from_card(void)
{
    static bool waiting;
    card_tile_t t = {0};
    if (waiting && xQueueReceive(card_done, &t, 0)) {
        if (t.data) map_add(t.data, t.tile, t.names);
        free(t.data);
        waiting = false;
    }
    if (!waiting && map_wanted(&t.x, &t.y)) waiting = xQueueSend(card_wanted, &t, 0);
}

// Keep the position for the next start: when the car stops, and every 30 s, because the power goes without a warning.
static void keep_place(void)
{
    static map_place_t kept;
    static int64_t kept_at;
    map_place_t now;
    if (!map_last(&now)) return;
    const double moved = hypot(now.x - kept.x, now.y - kept.y) * now.meters_per_unit;
    const int64_t time = esp_timer_get_time();
    if (moved < 10 || (map_info()->speed > 2 && time - kept_at < 30 * 1000000)) return;
    if (nvs_set_blob(settings, "place", &now, sizeof now) == ESP_OK) nvs_commit(settings);
    kept = now, kept_at = time;
}

// The position for the log
static void share_place(void)
{
    map_place_t p;
    const float speed = map_info()->speed;
    const bool there = map_last(&p) && !isnan(speed) && !demo_wanted;
    const double world = 1 << 26, latitude = there ? atan(sinh(M_PI * (1 - 2 * p.y / world))) * 180 / M_PI : 0, longitude = there ? p.x / world * 360 - 180 : 0;
    taskENTER_CRITICAL(&lock);
    shared.located = there, shared.latitude = latitude, shared.longitude = longitude, shared.gps_speed = speed;
    shared.limit = there ? map_info()->limit : 0;
    taskEXIT_CRITICAL(&lock);
}

static void keep_home(void)
{
    const map_home_t home = map_home();
    if (nvs_set_blob(settings, "home", &home, sizeof home) == ESP_OK) nvs_commit(settings);
}

// The theme of the phone: show it
static void keep_colors(void)
{
    if (bsp_display_lock(1000) != ESP_OK) return; // the next connection sends them again
    const int theme = map_phone_style();
    by_phone = true;
    if (theme != gauge_ui_map_style()) gauge_ui_set_map_style(theme);
    by_phone = false;
    bsp_display_unlock();
    if (theme == MAP_PHONE && nvs_set_blob(settings, "colors", map_colors(), sizeof(map_colors_t)) == ESP_OK) nvs_commit(settings);
}

// The map is drawn by both cores. While nothing lies over it, its strips go to the panel without LVGL: one core draws the even
// strips, the other the odd ones, and they send them in turn while the other draws. LVGL's own way takes twice as long.
static TaskHandle_t map_helper;
static SemaphoreHandle_t map_helped, map_turn[2];
static raster_t *map_raster;
static volatile bool map_changed; // and it is not on the glass yet
static struct { uint16_t *pixels; int stride, left, right, top, bottom; } half; // pixels NULL: the odd strips

static volatile bool map_signs_changed = true;
static void (*painter)(uint16_t *pixels, int stride, int left, int right, int top, int bottom); // of a face that is not the map; NULL: the map
static bool map_all; // send the signs too. Mostly they are on the glass already, and the bus of the panel is what takes longest

static void map_strips(int core, raster_t *raster)
{
    for (int i = core; i * DISPLAY_STRIP_ROWS < MAP_SIZE; i += 2) {
        display_strip_t strip, part[3];
        display_strip(i, &strip);
        int16_t from[3] = {0}, to[3] = {MAP_SIZE};
        const int parts = painter ? 1 : map_parts(strip.top, strip.bottom, map_all, from, to);
        uint16_t *pixels = strip.pixels;
        for (int k = 0; k < parts; k++) {
            part[k] = (display_strip_t){pixels, from[k], to[k], strip.top, strip.bottom};
            const int stride = to[k] - from[k];
            uint16_t *const origin = pixels - strip.top * stride - from[k];
            if (painter) painter(origin, stride, from[k], to[k], strip.top, strip.bottom);
            else map_paint(raster, origin, stride, from[k], to[k], strip.top, strip.bottom);
            display_strip_pack(&part[k]);
            pixels += (stride * (strip.bottom - strip.top) + 7) & ~7; // the packing needs multiples of 16 bytes
        }
        xSemaphoreTake(map_turn[core], portMAX_DELAY);
        display_strip_wait(i);
        for (int k = 0; k < parts; k++) display_strip_send(&part[k]);
        xSemaphoreGive(map_turn[!core]);
    }
}

static void map_help_task(void *arg)
{
    raster_t *raster = raster_new();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (half.pixels) map_paint(raster, half.pixels, half.stride, half.left, half.right, half.top, half.bottom);
        else map_strips(1, raster);
        xSemaphoreGive(map_helped);
    }
}

// With the display locked
static void draw_strips(void)
{
    half.pixels = NULL;
    xSemaphoreGive(map_turn[0]);
    xTaskNotifyGive(map_helper);
    map_strips(0, map_raster);
    xSemaphoreTake(map_helped, portMAX_DELAY);
    xSemaphoreTake(map_turn[MAP_SIZE / DISPLAY_STRIP_ROWS % 2 == 0], 0); // the one for the strip after the last
}

static void map_draw(void)
{
    map_all = map_signs_changed;
    map_changed = map_signs_changed = false;
    draw_strips();
}

bool app_map_direct(bool signs)
{
    if (signs) map_signs_changed = true;
    if (!gauge_ui_map_alone() || !display_direct()) return false;
    return map_changed = true;
}

// For LVGL, when it draws the map: all of it or a part
void app_map_paint(uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    map_signs_changed = true; // LVGL may have put something else on the glass
    const int middle = bottom - top <= 48 ? (top + bottom) / 2 : bottom; // the largest that a raster can hold is 48 rows
    if (middle == bottom) {
        for (int y = top; y < bottom; y += 48) map_paint(map_raster, pixels, stride, left, right, y, y + 48 < bottom ? y + 48 : bottom);
        return;
    }
    half.pixels = pixels, half.stride = stride, half.left = left, half.right = right, half.top = middle, half.bottom = bottom;
    xTaskNotifyGive(map_helper);
    if (middle > top) map_paint(map_raster, pixels, stride, left, right, top, middle);
    xSemaphoreTake(map_helped, portMAX_DELAY);
}

bool app_paint(void (*paint)(uint16_t *pixels, int stride, int left, int right, int top, int bottom))
{
    if (!map_helper || !display_direct()) return false;
    if (display_dumping()) return true;
    painter = paint;
    draw_strips();
    painter = NULL;
    return true;
}

// Draws the roads and buildings for the next seconds, in the time that the others leave.
static void map_wide_task(void *arg)
{
    raster_t *raster = raster_new_wide();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const int64_t start = esp_timer_get_time();
        if (!map_wide_wanted()) continue;
        while (map_wide_paint(raster)) vTaskDelay(1);
        ESP_LOGI(TAG, "map: wide picture in %d ms", (int)((esp_timer_get_time() - start) / 1000));
    }
}

static void show_note(uint8_t *data, size_t size)
{
    if (size < 3 || data[0] > NOTE_CALL) return; // the warnings come from the car only
    data[size - 1] = 0;
    const char *title = (const char *)data + 1, *detail = title + strlen(title) + 1;
    if (detail >= (const char *)data + size) detail = "";
    if (bsp_display_lock(1000) != ESP_OK) return;
    gauge_ui_note(data[0], title, detail);
    bsp_display_unlock();
}

static void map_task(void *arg)
{
    TaskHandle_t wide;
    // Its stack is in external memory: it does not write to the flash
    if (xTaskCreatePinnedToCoreWithCaps(map_wide_task, "map3", 4096, NULL, 1, &wide, 0, MALLOC_CAP_SPIRAM) != pdPASS) abort();
    map_place_t place;
    size_t place_size = sizeof place;
    if (nvs_get_blob(settings, "place", &place, &place_size) == ESP_OK && place_size == sizeof place) {
        map_set_last(&place);
        map_reset();
    }
    map_home_t home;
    size_t home_size = sizeof home;
    if (nvs_get_blob(settings, "home", &home, &home_size) == ESP_OK && home_size == sizeof home) map_set_home(home);
    int64_t before = esp_timer_get_time(), logged = before, busy = 0;
    int frames = 0;
    for (;;) {
        // While LVGL draws the map, nothing may change it
        phone_message_t m;
        for (int wait = gauge_ui_map_visible() ? 0 : 50; phone_link_receive(&m, wait); wait = 0) {
            if (bsp_display_lock(1000) != ESP_OK) {
                free(m.data);
                continue;
            }
            if (m.type == 0) {
                if (!demo_wanted) map_reset(); // else the phone has gone, and the demo goes on
            }
            else if (m.type == MAP_DEMO && m.size == 1) demo_wanted = m.data[0];
            else if (m.type == MAP_CLOCK && m.size == 3) sensors_set_clock(m.data[0] % 24, m.data[1] % 60, m.data[2] % 60);
            else if (m.type == MAP_DATE && m.size == 3) sensors_set_date(2000 + m.data[0] % 100, m.data[1], m.data[2]);
            else if (m.type == MAP_NOTE) show_note(m.data, m.size);
            else if (m.type == MAP_UNITS && m.size == 1) {
                by_phone = true;
                if (gauge_ui_us() != (m.data[0] != 0)) gauge_ui_set_units(m.data[0]);
                by_phone = false;
            }
            else if (!map_message(m.type, m.data, m.size)) ESP_LOGW(TAG, "Bad map message, type %d", m.type);
            else if (m.type == MAP_HOME) keep_home();
            else if (m.type == MAP_CAR && nvs_set_u8(settings, "car", map_car()) == ESP_OK) nvs_commit(settings);
            else if (m.type == MAP_COLORS) keep_colors();
            bsp_display_unlock();
            free(m.data);
        }
        keep_place();
        share_place();
        if (!gauge_ui_map_visible()) continue;
        if (display_dumping()) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        int64_t start = esp_timer_get_time();
        float dt = (start - before) / 1e6f;
        before = start;
        if (bsp_display_lock(1000) != ESP_OK) continue;
        take_from_card();
        const map_frame_t frame = map_begin(dt < 1 ? dt : 1);
        face_map_show(frame, map_info());
        const bool draw = map_changed && gauge_ui_map_alone();
        if (draw) map_draw();
        bsp_display_unlock();
        if (map_wide_wanted()) xTaskNotifyGive(wide);
        busy += esp_timer_get_time() - start;
        if (!draw) vTaskDelay(pdMS_TO_TICKS(frame == MAP_NEW ? 40 : 15));
        else if (map_loading()) vTaskDelay(pdMS_TO_TICKS(120)); // a new place: leave the time to those that read and draw it, so that it is there sooner
        if (draw && ++frames == 400) {
            ESP_LOGI(TAG, "map: %.1f frames/s, %.1f ms to draw", frames * 1e6 / (start - logged), busy / 1e3 / frames);
            logged = start, busy = 0, frames = 0;
        }
    }
}

// Without one of them the gauge would look alive, and a part of it would be dead
static void start_task(TaskFunction_t run, const char *name, int stack, int priority, int core)
{
    if (xTaskCreatePinnedToCore(run, name, stack, NULL, priority, NULL, core) != pdPASS) {
        ESP_LOGE(TAG, "No memory for the task %s", name);
        abort();
    }
}

static void obd_task(void *arg)
{
    gauge_data_t idle = {.link = LINK_SCANNING};
    for (int i = 0; i < CH_COUNT; i++) idle.v[i] = NAN;
    ble_link_init(); // makes the queue that the map reads
    card_wanted = xQueueCreate(2, sizeof(card_tile_t)), card_done = xQueueCreate(1, sizeof(card_tile_t));
    start_task(card_task, "card", 5120, 3, 0);
    start_task(map_task, "map", 5120, 3, 1);
    for (;;) {
        interrupt = false; // before the choices are read, so that no change is lost
        idle.link = LINK_SCANNING;
        publish(&idle);
        if (discovering) {
            ble_link_discover(on_seen, DISCOVER_MS, &interrupt);
            if (!interrupt) discovering = false;
            continue;
        }
        device_t d;
        bool have = app_paired(&d);
        if (!ble_link_scan(have ? &d : NULL, 10000, &interrupt)) continue;
        idle.link = LINK_CONNECTING;
        publish(&idle);
        connect_result_t result = ble_link_connect();
        if (result != CONNECT_OK) {
            idle.link = result == CONNECT_NOT_OBD ? LINK_NOT_OBD : LINK_SCANNING;
            publish(&idle);
            wait_unless_interrupted(result == CONNECT_NOT_OBD ? 10000 : 1000);
            continue;
        }
        obd_session(publish, &interrupt);
        ble_link_disconnect();
        if (shared.link == LINK_NO_ECU) wait_unless_interrupted(ECU_RETRY_MS);
    }
}

// USB serial lines: "T hh:mm:ss" sets the clock, "F n" shows a face, "O n" opens a page (page_t),
// "U 0" and "U 1" set the units, "R n" turns the picture (0 to 3 quarters, 4: by gravity), "B" scans, "L" lists what was found, "P n" pairs with entry n,
// "S" sends a screenshot, "E 1" starts the demo and "E 0" ends it, "M n" sets the map style, "X" forgets the adapter, "N" lists the paired phones, "N n" unpairs phone n, "Y 1" and "Y 0" answer the one that wants to pair, "K b p" acts as press p (press_t) of button b (button_id_t), "G" logs the G reading,
// "Z" lists the logs of the drives and "Z name offset" sends one (tools/get_logs.py),
// "A module request ..." asks the car, only with the services that read (obd_ask, tools/ask_car.py),
// "D type hex" does as if the phone had sent this message (map.h).
static void on_press(void *arg) { gauge_ui_press((uintptr_t)arg >> 8, (uintptr_t)arg & 0xFF); }

static void on_open(void *arg) { gauge_ui_open((intptr_t)arg); }

// The task of LVGL does it: a change of the face draws two screens, and the stack of the others is too small for that.
static void press(button_id_t button, press_t p)
{
    if (bsp_display_lock(1000) != ESP_OK) return;
    lv_async_call(on_press, (void *)(uintptr_t)(button << 8 | p));
    bsp_display_unlock();
}

static void run_line(const char *line)
{
    int h, m, s;
    if (sscanf(line, "T %d:%d:%d", &h, &m, &s) == 3) {
        sensors_set_clock(h, m, s);
    } else if (sscanf(line, "F %d", &h) == 1) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        gauge_ui_show(h);
        bsp_display_unlock();
    } else if (sscanf(line, "O %d", &h) == 1 && h >= PAGE_FACES && h <= PAGE_PHONES) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        lv_async_call(on_open, (void *)(intptr_t)h);
        bsp_display_unlock();
    } else if (sscanf(line, "U %d", &h) == 1 || sscanf(line, "R %d", &m) == 1) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        if (line[0] == 'U') gauge_ui_set_units(h);
        else gauge_ui_set_rotation(m);
        bsp_display_unlock();
    } else if (sscanf(line, "K %d %d", &h, &m) == 2) {
        press(h, m);
    } else if (sscanf(line, "E %d", &h) == 1) {
        demo_wanted = h;
    } else if (line[0] == 'B') {
        app_scan(true);
    } else if (line[0] == 'L' || sscanf(line, "P %d", &m) == 1) {
        static device_t found[MAX_DEVICES];
        int n = app_devices(found, MAX_DEVICES);
        if (line[0] == 'P' && m >= 0 && m < n) app_pair(&found[m]);
        for (int i = 0; line[0] == 'L' && i < n; i++)
            ESP_LOGI(TAG, "device %d: %s, RSSI %d%s", i, found[i].name, found[i].rssi, found[i].obd ? ", OBD" : "");
    } else if (sscanf(line, "M %d", &h) == 1) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        gauge_ui_set_map_style(h);
        bsp_display_unlock();
    } else if (sscanf(line, "D %d %n", &h, &m) == 1) {
        uint8_t data[160];
        size_t n = 0;
        for (const char *c = line + m; n < sizeof data && sscanf(c, "%2hhx", &data[n]) == 1; c += 2) n++;
        phone_link_inject(h, data, n);
    } else if (line[0] == 'Z') {
        const card_tile_t t = {.request = strdup(line + 1)};
        if (!xQueueSend(card_wanted, &t, pdMS_TO_TICKS(2000))) free(t.request);
    } else if (line[0] == 'S') {
        display_dump();
    } else if (line[0] == 'X') {
        app_forget();
    } else if (sscanf(line, "N %d", &h) == 1) {
        app_phone_unpair(h);
    } else if (line[0] == 'N') {
        static pairing_t p;
        app_phones(&p);
        ESP_LOGI(TAG, "%d paired phones%s%s", p.phones.count, p.asking ? ", this one wants to pair: " : "", p.asking ? p.guest.name : "");
        for (int i = 0; i < p.phones.count; i++) ESP_LOGI(TAG, "phone %d: %s%s", i, p.phones.list[i].name, i == p.current ? ", connected" : "");
    } else if (sscanf(line, "Y %d", &h) == 1) {
        app_phone_answer(h);
    } else if (line[0] == 'A') {
        if (shared.link != LINK_LIVE) printf("ASK no car\n");
        else if (!obd_ask(line + (line[1] ? 2 : 1))) printf("ASK refused\n");
    } else if (line[0] == 'G') {
        ESP_LOGI(TAG, "right %.2f g, forward %.2f g", shared.g_right, shared.g_forward);
    }
}

void app_find_gas(void) { phone_link_send((const uint8_t[]){2}, 1); }

// Once a second to the phone: 1, link state, then all channels and the G forces (i16, little endian; -32768: missing)
static void send_car(const gauge_data_t *d)
{
    uint8_t out[2 + 2 * (CH_COUNT + 2)] = {1, d->link};
    for (int i = 0; i < CH_COUNT + 2; i++) {
        const float v = i < CH_COUNT ? d->v[i] * (i == CH_RPM ? 1 : i == CH_VOLTS ? 100 : 10) : (i == CH_COUNT ? d->g_right : d->g_forward) * 1000;
        const int16_t n = isnan(v) ? INT16_MIN : (int16_t)lroundf(fminf(fmaxf(v, -32767), 32767));
        out[2 + 2 * i] = n, out[3 + 2 * i] = n >> 8;
    }
    phone_link_send(out, sizeof out);
}

static void time_sprint(void)
{
    static sprint_t sprints[2]; // metric, US
    static bool started, demo;
    if (demo_wanted) { // it has a sprint of its own
        demo = true;
        return;
    }
    if (!started) {
        started = true;
        for (int i = 0; i < 2; i++) {
            sprint_result_t best;
            size_t size = sizeof best;
            if (nvs_get_blob(settings, i ? "sprint_us" : "sprint", &best, &size) != ESP_OK || size != sizeof best) best = (sprint_result_t){NAN, NAN};
            sprint_reset(&sprints[i], best);
        }
    }
    static bool was_us;
    const bool us = gauge_ui_us();
    if (us != was_us || demo) sprint_reset(&sprints[us], sprints[us].best);
    was_us = us, demo = false;
    sprint_t *s = &sprints[us];
    const float speed = shared.link == LINK_LIVE ? shared.v[CH_SPEED] : NAN;
    // The speed is read often enough only while a face shows it
    if (sprint_tick(s, gauge_ui_channels() & BIT_OF(CH_SPEED) ? speed : NAN, shared.g_forward, esp_timer_get_time() / 1000, us ? 96.56064f : 100)) {
        nvs_set_blob(settings, us ? "sprint_us" : "sprint", &s->best, sizeof s->best);
        nvs_commit(settings);
    }
    taskENTER_CRITICAL(&lock);
    shared.sprint = *s;
    taskEXIT_CRITICAL(&lock);
}

static void sensor_task(void *arg)
{
    static button_state_t buttons[BUTTONS];
    int64_t before = esp_timer_get_time();
    char line[340];
    int len = 0;
    for (unsigned tick = 0;; tick++) {
        int64_t now = esp_timer_get_time();
        const bool down[BUTTONS] = {[BUTTON_BOOT] = gpio_get_level(BOOT_BUTTON) == 0, [BUTTON_PWR] = sensors_pwr_button()};
        static int both;
        if (button_both(buttons, down, &both)) demo_wanted = !demo_wanted;
        for (int i = 0; i < BUTTONS; i++) {
            press_t p = button_update(&buttons[i], down[i], (now - before) / 1000);
            if (p == PRESS_NONE) continue;
            ESP_LOGI(TAG, "button %d, press %d", i, p);
            press(i, p);
        }
        before = now;

        float right = 0, forward = 0;
        bool g_ok = sensors_read_g(&right, &forward);
        float felt_right, felt_up;
        sensors_read_felt(&felt_right, &felt_up);
        int h = -1, m = 0, s = 0;
        bool clock_due = tick % 10 == 0;
        if (clock_due && !sensors_read_clock(&h, &m, &s)) h = -1;
        int year = 0, month = 0, day = 0;
        if (clock_due && !sensors_read_date(&year, &month, &day)) year = 0;
        int up = sensors_up_side();
        taskENTER_CRITICAL(&lock);
        shared.up_side = up;
        shared.felt_right = felt_right, shared.felt_up = felt_up;
        if (g_ok) shared.g_right = right, shared.g_forward = forward;
        if (clock_due) shared.hour = h, shared.minute = m, shared.second = s, shared.year = year, shared.month = month, shared.day = day;
        taskEXIT_CRITICAL(&lock);

        time_sprint();
        if (tick % 50 == 0) send_car(&shared);
        static phones_t phones;
        if (tick % 50 == 10 && phone_link_tick(&phones) && nvs_set_blob(settings, "phones", &phones, sizeof phones) == ESP_OK) nvs_commit(settings);
        if (tick % 50 == 25 && demo_wanted) {
            uint8_t out[1 + DEMO_SAYS] = {5};
            phone_link_send(out, 1 + demo_say(out + 1));
        }

        for (int c; (c = getchar()) != EOF;) {
            if (c == '\n' || c == '\r') {
                line[len] = 0;
                run_line(line);
                len = 0;
            } else if (len + 1 < (int)sizeof line) {
                line[len++] = c;
            }
        }
        clearerr(stdin);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(nvs_open("gauge", NVS_READWRITE, &settings));
    int32_t face = 0;
    nvs_get_i32(settings, "face", &face);
    uint8_t us = 0;
    nvs_get_u8(settings, "us_units", &us);
    uint8_t rotation = 0;
    nvs_get_u8(settings, "rotation", &rotation);
    if (rotation > ROTATION_AUTO) rotation = 0;
    shared.up_side = -1;
    devices_lock = xSemaphoreCreateMutex();
    size_t size = sizeof paired;
    have_paired = nvs_get_blob(settings, "adapter", &paired, &size) == ESP_OK && size == sizeof paired;
    for (int i = 0; i < CH_COUNT; i++) shared.v[i] = NAN;
    static phones_t phones;
    size = sizeof phones;
    if (nvs_get_blob(settings, "phones", &phones, &size) == ESP_OK && size == sizeof phones && phones.count <= PHONES_MOST) phone_link_set_phones(&phones);

    map_reserve();
    map_raster = raster_new();
    map_helped = xSemaphoreCreateBinary(), map_turn[0] = xSemaphoreCreateBinary(), map_turn[1] = xSemaphoreCreateBinary();
    if (!map_helped || !map_turn[0] || !map_turn[1] || xTaskCreatePinnedToCore(map_help_task, "map2", 4096, NULL, 5, &map_helper, 0) != pdPASS) abort();
    if (!display_start()) {
        ESP_LOGE(TAG, "Display did not start");
        return;
    }
    sensors_init(bsp_i2c_get_handle());
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    gauge_ui_create(face, us, rotation);
    lv_timer_create(redraw, 33, NULL);
    static map_colors_t colors;
    size_t colors_size = sizeof colors;
    if (nvs_get_blob(settings, "colors", &colors, &colors_size) == ESP_OK && colors_size == sizeof colors) map_set_colors(&colors);
    uint8_t map_style = MAP_NIGHT;
    nvs_get_u8(settings, "map_style", &map_style);
    uint8_t car = CAR_ARROW;
    nvs_get_u8(settings, "car", &car);
    map_set_car(car);
    gauge_ui_set_map_style(map_style < MAP_STYLES ? map_style : MAP_NIGHT);
    uint8_t brightness = 100;
    nvs_get_u8(settings, "brightness", &brightness);
    gauge_ui_set_brightness(brightness);
    ESP_ERROR_CHECK(gpio_set_direction(BOOT_BUTTON, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_BUTTON, GPIO_PULLUP_ONLY));
    bsp_display_unlock();
    start_task(sensor_task, "sensors", 4096, 4, 0);
    // Above the drawing task (6): it waits most of the time, and a reply must not wait for a redraw.
    start_task(obd_task, "obd", 6144, 7, 0);
}
