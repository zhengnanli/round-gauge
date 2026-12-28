#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ble_link.h"
#include "button.h"
#include "card.h"
#include "bsp/esp-bsp.h"
#include "display.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gauge.h"
#include "nvs_flash.h"
#include "obd.h"
#include "phone_link.h"
#include "raster.h"
#include "sensors.h"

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

static void redraw(lv_timer_t *t)
{
    taskENTER_CRITICAL(&lock);
    gauge_data_t d = shared;
    taskEXIT_CRITICAL(&lock);
    gauge_ui_update(&d);

    // Remember the face and the brightness once they have stayed for 3 s.
    static int32_t last[2], saved[2] = {-1, -1};
    static uint32_t changed;
    const int32_t values[2] = {gauge_ui_face(), gauge_ui_brightness()};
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

void app_map_style_changed(int style)
{
    nvs_set_u8(settings, "map_style", style);
    nvs_commit(settings);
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
typedef struct { int x, y; uint8_t *data; size_t tile, names; } card_tile_t; // data NULL: could not be read
static QueueHandle_t card_wanted, card_done;

static void card_task(void *arg)
{
    int64_t start = esp_timer_get_time();
    int maps = card_mount() ? card_open("/sd") : 0;
    ESP_LOGI(TAG, "%d maps on the SD card, read in %d ms", maps, (int)((esp_timer_get_time() - start) / 1000));
    for (int failures = 0;;) {
        card_tile_t t;
        xQueueReceive(card_wanted, &t, portMAX_DELAY);
        start = esp_timer_get_time();
        t.data = card_read(t.x, t.y, &t.tile, &t.names);
        ESP_LOGI(TAG, "map: tile from the card, %u bytes in %d ms", t.data ? (unsigned)t.tile : 0, (int)((esp_timer_get_time() - start) / 1000));
        failures = t.data ? 0 : failures + 1;
        if (failures == 5) card_close(); // pulled out, or damaged: the phone sends the tiles
        xQueueSend(card_done, &t, portMAX_DELAY);
    }
}

static void take_from_card(void)
{
    static bool waiting;
    card_tile_t t;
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

static void keep_home(void)
{
    const map_home_t home = map_home();
    if (nvs_set_blob(settings, "home", &home, sizeof home) == ESP_OK) nvs_commit(settings);
}

// A new theme on the phone: show it. The same one again, after a new connection: the driver may have chosen another style here.
static void keep_colors(void)
{
    static map_colors_t kept;
    size_t size = sizeof kept;
    if (!kept.set && (nvs_get_blob(settings, "colors", &kept, &size) != ESP_OK || size != sizeof kept)) kept = (map_colors_t){0};
    const map_colors_t *now = map_colors();
    if (kept.set && kept.light == now->light && !memcmp(kept.colors, now->colors, sizeof kept.colors)) return;
    if (bsp_display_lock(1000) != ESP_OK) return; // the next connection sends them again
    gauge_ui_set_map_style(MAP_PHONE);
    bsp_display_unlock();
    kept = *now;
    if (nvs_set_blob(settings, "colors", &kept, sizeof kept) == ESP_OK) nvs_commit(settings);
}

static uint16_t *map_target;
static TaskHandle_t map_helper;

// Draws half of the map on the other core.
static void map_help_task(void *map)
{
    raster_t *raster = raster_new();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        map_paint(raster, map_target);
        xTaskNotifyGive((TaskHandle_t)map);
    }
}

static void map_task(void *arg)
{
    raster_t *raster = raster_new();
    xTaskCreatePinnedToCore(map_help_task, "map2", 3072, xTaskGetCurrentTaskHandle(), 2, &map_helper, 0);
    uint16_t *pixels[2];
    for (int i = 0; i < 2; i++) {
        pixels[i] = heap_caps_aligned_calloc(64, MAP_SIZE * MAP_SIZE, 2, MALLOC_CAP_SPIRAM);
        if (!pixels[i]) abort();
    }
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
    int back = 0, shown = 0, frames = 0;
    for (;;) {
        phone_message_t m;
        for (int wait = gauge_ui_map_visible() ? 0 : 50; phone_link_receive(&m, wait); wait = 0) {
            if (m.type == 0) map_reset();
            else if (m.type == MAP_CLOCK && m.size == 3) sensors_set_clock(m.data[0] % 24, m.data[1] % 60, m.data[2] % 60);
            else if (!map_message(m.type, m.data, m.size)) ESP_LOGW(TAG, "Bad map message, type %d", m.type);
            else if (m.type == MAP_HOME) keep_home();
            else if (m.type == MAP_COLORS) keep_colors();
            free(m.data);
        }
        keep_place();
        if (!gauge_ui_map_visible()) continue;
        if (display_dumping()) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        int64_t start = esp_timer_get_time();
        float dt = (start - before) / 1e6f;
        before = start;
        take_from_card();
        const map_frame_t frame = map_begin(dt < 1 ? dt : 1);
        if (frame == MAP_NEW) {
            map_target = pixels[back];
            xTaskNotifyGive(map_helper);
            map_paint(raster, pixels[back]);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
        if (frame == MAP_NEW) busy += esp_timer_get_time() - start, frames++;
        if (bsp_display_lock(1000) == ESP_OK) {
            if (frame == MAP_NEW) shown = back, back = !back;
            face_map_show(frame == MAP_NOTHING ? NULL : pixels[shown], map_info());
            bsp_display_unlock();
        }
        if (frames == 100) {
            ESP_LOGI(TAG, "map: %.1f frames/s, %.0f ms to draw", frames * 1e6 / (start - logged), busy / 1e3 / frames);
            logged = start, busy = 0, frames = 0;
        }
        int spent = (esp_timer_get_time() - start) / 1000;
        vTaskDelay(pdMS_TO_TICKS(spent < 28 ? 33 - spent : 5));
    }
}

static void obd_task(void *arg)
{
    gauge_data_t idle = {.link = LINK_SCANNING};
    for (int i = 0; i < CH_COUNT; i++) idle.v[i] = NAN;
    ble_link_init(); // makes the queue that the map reads
    card_wanted = xQueueCreate(1, sizeof(card_tile_t)), card_done = xQueueCreate(1, sizeof(card_tile_t));
    xTaskCreatePinnedToCore(card_task, "card", 5120, NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(map_task, "map", 5120, NULL, 3, NULL, 1);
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
// "S" sends a screenshot, "M n" sets the map style, "X" forgets the adapter, "K b p" acts as press p (press_t) of button b (button_id_t), "G" logs the G reading,
// "D type hex" does as if the phone had sent this message (map.h).
static void press(button_id_t button, press_t p)
{
    if (bsp_display_lock(1000) != ESP_OK) return;
    gauge_ui_press(button, p);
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
    } else if (sscanf(line, "O %d", &h) == 1 && h >= PAGE_FACES && h <= PAGE_BLUETOOTH) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        gauge_ui_open(h);
        bsp_display_unlock();
    } else if (sscanf(line, "U %d", &h) == 1 || sscanf(line, "R %d", &m) == 1) {
        if (bsp_display_lock(1000) != ESP_OK) return;
        if (line[0] == 'U') gauge_ui_set_units(h);
        else gauge_ui_set_rotation(m);
        bsp_display_unlock();
    } else if (sscanf(line, "K %d %d", &h, &m) == 2) {
        press(h, m);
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
    } else if (line[0] == 'S') {
        display_dump();
    } else if (line[0] == 'X') {
        app_forget();
    } else if (line[0] == 'G') {
        ESP_LOGI(TAG, "right %.2f g, forward %.2f g", shared.g_right, shared.g_forward);
    }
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
        for (int i = 0; i < BUTTONS; i++) {
            press_t p = button_update(&buttons[i], down[i], (now - before) / 1000);
            if (p == PRESS_NONE) continue;
            ESP_LOGI(TAG, "button %d, press %d", i, p);
            press(i, p);
        }
        before = now;

        float right = 0, forward = 0;
        bool g_ok = sensors_read_g(&right, &forward);
        int h = -1, m = 0, s = 0;
        bool clock_due = tick % 10 == 0;
        if (clock_due && !sensors_read_clock(&h, &m, &s)) h = -1;
        int up = sensors_up_side();
        taskENTER_CRITICAL(&lock);
        shared.up_side = up;
        if (g_ok) shared.g_right = right, shared.g_forward = forward;
        if (clock_due) shared.hour = h, shared.minute = m, shared.second = s;
        taskEXIT_CRITICAL(&lock);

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
    gauge_ui_set_map_style(map_style < MAP_STYLES ? map_style : MAP_NIGHT);
    uint8_t brightness = 100;
    nvs_get_u8(settings, "brightness", &brightness);
    gauge_ui_set_brightness(brightness);
    ESP_ERROR_CHECK(gpio_set_direction(BOOT_BUTTON, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(BOOT_BUTTON, GPIO_PULLUP_ONLY));
    bsp_display_unlock();
    xTaskCreatePinnedToCore(sensor_task, "sensors", 4096, NULL, 4, NULL, 0);
    // Above the drawing task (6): it waits most of the time, and a reply must not wait for a redraw.
    xTaskCreatePinnedToCore(obd_task, "obd", 6144, NULL, 7, NULL, 0);
}
