#include "lvgl_private.h"
#include "display.h"
#include <stdio.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "rotate.h"

// bsp_display_start() draws into PSRAM, and the SPI driver then copies each strip
// into a new 46 KB block of internal memory. With Bluetooth running that block is
// not available and the strip is lost. These two buffers are internal and fixed.
#define STRIP_ROWS DISPLAY_STRIP_ROWS

static const char *TAG = "display";

// The CO5300 accepts areas with even start and odd end coordinates only.
static void align_area(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static uint16_t *capture; // PSRAM, a copy of what the panel got

// The adapter calls this last, with packed pixels in the panel's byte order.
// Turning the strip earlier does not work: the adapter packs the rows by LVGL's
// stride, which is the one of the strip before the turn.
static esp_err_t draw(lv_display_t *d, esp_lcd_panel_handle_t panel, int x0, int y0, int x1, int y1,
                      const void *pixels, void *arg)
{
    lv_area_t a = {x0, y0, x1 - 1, y1 - 1};
    const uint8_t *out = rotate_strip(&a, pixels);
    if (capture) {
        int w = lv_area_get_width(&a);
        for (int y = a.y1; y <= a.y2; y++)
            memcpy(&capture[y * BSP_LCD_H_RES + a.x1], out + (y - a.y1) * w * 2, w * 2);
    }
    return esp_lcd_panel_draw_bitmap(panel, a.x1, a.y1, a.x2 + 1, a.y2 + 1, out);
}

// LVGL's own wait for the end of a transfer is an empty loop that occupies a core.
// The adapter notifies its task at the end; another task that draws looks once per tick.
static void wait_for_panel(lv_display_t *d)
{
    while (d->flushing) ulTaskNotifyTake(pdTRUE, 1);
}

static lv_display_t *display;
static esp_lcd_panel_handle_t panel;
static uint16_t *turned; // the third strip, see rotate.c

bool display_direct(void) { return lv_display_get_rotation(display) == LV_DISPLAY_ROTATION_0 || lv_display_get_rotation(display) == LV_DISPLAY_ROTATION_180; }

// The panel shows its rows from the top 59 times a second. This signal falls when it begins.
// It needs 17 ms for all rows and the bus 22 ms. What is sent just behind the row that it shows is seen the next time,
// all at once, if the last rows arrive before the panel comes round again: 33 ms after the signal.
#define FRAME_SIGNAL GPIO_NUM_13
#define ROW_NS 36000 // a little more than it takes
static SemaphoreHandle_t frame_begins;
static volatile int64_t frame_began;

static void on_frame_signal(void *arg)
{
    BaseType_t woken = pdFALSE;
    frame_began = esp_timer_get_time();
    xSemaphoreGiveFromISR(frame_begins, &woken);
    portYIELD_FROM_ISR(woken);
}

static bool frame_signal_start(void)
{
    const gpio_config_t input = {.pin_bit_mask = BIT64(FRAME_SIGNAL), .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_NEGEDGE};
    // The driver of the touch has installed the service for the interrupts
    return (frame_begins = xSemaphoreCreateBinary()) && gpio_config(&input) == ESP_OK && gpio_isr_handler_add(FRAME_SIGNAL, on_frame_signal, NULL) == ESP_OK;
}

void display_strip_wait(int i)
{
    static int64_t began;
    if (i == 0) {
        xSemaphoreTake(frame_begins, 0); // an old one
        xSemaphoreTake(frame_begins, pdMS_TO_TICKS(40));
        began = frame_began;
    }
    const int64_t left = began + (int64_t)LV_MIN((i + 1) * STRIP_ROWS, BSP_LCD_V_RES) * ROW_NS / 1000 - esp_timer_get_time();
    if (left > 0) esp_rom_delay_us(left); // less than a strip takes
}

static uint16_t *strip_memory(int i)
{
    if (i < 2) wait_for_panel(display); // LVGL's last strip
    uint16_t *const memory[] = {(uint16_t *)display->buf_1->data, (uint16_t *)display->buf_2->data, turned}; // the last strip is in the third: LVGL does not need that one soon
    return memory[i % 3];
}

void display_strip(int i, display_strip_t *s)
{
    s->pixels = strip_memory(i);
    s->top = i * STRIP_ROWS;
    s->bottom = LV_MIN(s->top + STRIP_ROWS, BSP_LCD_V_RES);
    if (lv_display_get_rotation(display) == LV_DISPLAY_ROTATION_0) return;
    const int top = s->top;
    s->top = BSP_LCD_V_RES - s->bottom, s->bottom = BSP_LCD_V_RES - top;
}

void display_strip_pack(display_strip_t *s)
{
    uint32_t *a = (uint32_t *)s->pixels, *b = a + (s->right - s->left) * (s->bottom - s->top) / 2; // two pixels each
    if (lv_display_get_rotation(display) == LV_DISPLAY_ROTATION_0) {
#if CONFIG_IDF_TARGET_ESP32S3
        for (; a + 8 <= b; a += 8) // 16 pixels at once: takes the low and the high bytes apart, and puts them together the other way
            __asm__ volatile("ee.vld.128.ip q0, %0, 0\n addi %0, %0, 16\n ee.vld.128.ip q1, %0, 0\n addi %0, %0, -16\n"
                             "ee.vunzip.8 q0, q1\n ee.vzip.8 q1, q0\n"
                             "ee.vst.128.ip q1, %0, 0\n addi %0, %0, 16\n ee.vst.128.ip q0, %0, 0\n addi %0, %0, -16" : "+r"(a) :: "memory");
#endif
        for (; a < b; a++) *a = (*a & 0x00FF00FF) << 8 | (*a >> 8 & 0x00FF00FF);
        return;
    }
    // Upside down: all bytes in the other order. The space up to 16 bytes at the end comes to the front.
    b = a + (((b - a) + 3) & ~3);
    s->pixels += (uint16_t *)b - s->pixels - (s->right - s->left) * (s->bottom - s->top);
#if CONFIG_IDF_TARGET_ESP32S3
    for (; a + 16 <= b; a += 8, b -= 8) { // 16 pixels from each end: swap the bytes, then the pairs, the fours and the eights
        uint32_t *end = b - 8;
#define TURN(low, high) "ee.vunzip.8 " low ", " high "\n ee.vzip.8 " high ", " low "\n ee.vunzip.16 " high ", " low "\n ee.vzip.16 " low ", " high "\n" \
                        "ee.vunzip.32 " low ", " high "\n ee.vzip.32 " high ", " low "\n" // the low half is in high now
#define STORE(low, high, to) "ee.vst.h.64.ip " low ", " to ", 8\n ee.vst.l.64.ip " low ", " to ", 8\n ee.vst.h.64.ip " high ", " to ", 8\n ee.vst.l.64.ip " high ", " to ", -24\n"
        __asm__ volatile("ee.vld.128.ip q0, %0, 16\n ee.vld.128.ip q1, %0, -16\n ee.vld.128.ip q2, %1, 16\n ee.vld.128.ip q3, %1, -16\n"
                         TURN("q0", "q1") TURN("q2", "q3") STORE("q0", "q1", "%1") STORE("q2", "q3", "%0") : "+r"(a), "+r"(end) :: "memory");
#undef TURN
#undef STORE
    }
#endif
    for (b--; a < b; a++, b--) {
        const uint32_t first = *a;
        *a = __builtin_bswap32(*b), *b = __builtin_bswap32(first);
    }
}

void display_strip_send(const display_strip_t *s)
{
    const bool over = lv_display_get_rotation(display) != LV_DISPLAY_ROTATION_0;
    const int left = over ? BSP_LCD_H_RES - s->right : s->left, top = over ? BSP_LCD_V_RES - s->bottom : s->top;
    const int w = s->right - s->left;
    for (int y = 0; capture && y < s->bottom - s->top; y++) memcpy(&capture[(top + y) * BSP_LCD_H_RES + left], s->pixels + y * w, w * 2);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_draw_bitmap(panel, left, top, left + s->right - s->left, top + s->bottom - s->top, s->pixels));
}

void display_frame(void (*draw)(uint16_t *pixels, int top, int bottom))
{
    for (int i = 0; i * STRIP_ROWS < BSP_LCD_V_RES; i++) {
        uint16_t *pixels = strip_memory(i);
        const int top = i * STRIP_ROWS, bottom = LV_MIN(top + STRIP_ROWS, BSP_LCD_V_RES);
        draw(pixels, top, bottom);
        display_strip_wait(i);
        if (capture) memcpy(&capture[top * BSP_LCD_H_RES], pixels, (bottom - top) * BSP_LCD_H_RES * 2);
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_draw_bitmap(panel, 0, top, BSP_LCD_H_RES, bottom, pixels));
    }
}

static volatile bool dumping;
bool display_dumping(void) { return dumping; }

void display_dump(void)
{
    uint16_t *copy = heap_caps_calloc(BSP_LCD_H_RES * BSP_LCD_V_RES, 2, MALLOC_CAP_SPIRAM);
    if (!copy) return;
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    capture = copy;
    lv_obj_invalidate(lv_screen_active());
    bsp_display_unlock();
    vTaskDelay(pdMS_TO_TICKS(500)); // the drawing task redraws it all, and the map goes on over it in its own way
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    capture = NULL;
    dumping = true;
    bsp_display_unlock();
    static char line[BSP_LCD_H_RES * 4 + 16];
    for (int y = 0; y < BSP_LCD_V_RES; y++) {
        int n = sprintf(line, "ROW %d ", y);
        for (int x = 0; x < BSP_LCD_H_RES; x++) n += sprintf(line + n, "%04x", __builtin_bswap16(copy[y * BSP_LCD_H_RES + x]));
        puts(line);
        vTaskDelay(pdMS_TO_TICKS(7)); // USB drops what the computer has not read
    }
    free(copy);
    dumping = false;
}

bool display_start(void)
{
    esp_lv_adapter_config_t adapter = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter.task_core_id = 1; // the helper of the map is on the other one (main.c)
    ESP_RETURN_ON_FALSE(esp_lv_adapter_init(&adapter) == ESP_OK, false, TAG, "LVGL adapter");

    const bsp_display_config_t bus = {.max_transfer_sz = BSP_LCD_H_RES * STRIP_ROWS * BSP_LCD_BITS_PER_PIXEL / 8};
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_FALSE(bsp_display_new(&bus, &panel, &io) == ESP_OK, false, TAG, "Panel");
    const esp_lv_adapter_display_config_t config = {
        .panel = panel,
        .panel_io = io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = STRIP_ROWS,
            .use_psram = false,
            .require_double_buffer = true,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    display = esp_lv_adapter_register_display(&config);
    ESP_RETURN_ON_FALSE(display, false, TAG, "Display buffers");
    lv_display_set_flush_wait_cb(display, wait_for_panel);
    void *strip = heap_caps_aligned_alloc(64, BSP_LCD_H_RES * STRIP_ROWS * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    ESP_RETURN_ON_FALSE(strip, false, TAG, "Rotation buffer");
    rotate_init(display, strip);
    turned = strip;
    const esp_lv_adapter_draw_bitmap_callbacks_t hook = {.custom_draw_bitmap = draw};
    ESP_RETURN_ON_FALSE(esp_lv_adapter_set_draw_bitmap_callbacks(display, &hook, NULL) == ESP_OK, false, TAG, "Draw hook");
    lv_display_add_event_cb(display, align_area, LV_EVENT_INVALIDATE_AREA, NULL);

    const bsp_display_cfg_t orientation = {.touch_flags = {.mirror_x = 1, .mirror_y = 1}};
    esp_lcd_touch_handle_t touch;
    ESP_RETURN_ON_FALSE(bsp_touch_new(&orientation, &touch) == ESP_OK, false, TAG, "Touch");
    const esp_lv_adapter_touch_config_t touch_config = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, touch);
    ESP_RETURN_ON_FALSE(esp_lv_adapter_register_touch(&touch_config), false, TAG, "Touch input");
    ESP_RETURN_ON_FALSE(frame_signal_start(), false, TAG, "Signal of the panel");
    return esp_lv_adapter_start() == ESP_OK;
}
