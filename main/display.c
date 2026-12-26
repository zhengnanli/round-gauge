#include "lvgl_private.h"
#include "display.h"
#include <stdio.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "rotate.h"

// bsp_display_start() draws into PSRAM, and the SPI driver then copies each strip
// into a new 46 KB block of internal memory. With Bluetooth running that block is
// not available and the strip is lost. These two buffers are internal and fixed.
#define STRIP_ROWS 24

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

static volatile bool dumping;
bool display_dumping(void) { return dumping; }

void display_dump(void)
{
    uint16_t *copy = heap_caps_calloc(BSP_LCD_H_RES * BSP_LCD_V_RES, 2, MALLOC_CAP_SPIRAM);
    if (!copy) return;
    dumping = true;
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    capture = copy;
    lv_obj_invalidate(lv_screen_active());
    bsp_display_unlock();
    vTaskDelay(pdMS_TO_TICKS(500)); // the drawing task redraws it all
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    capture = NULL;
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
    const esp_lv_adapter_config_t adapter = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    ESP_RETURN_ON_FALSE(esp_lv_adapter_init(&adapter) == ESP_OK, false, TAG, "LVGL adapter");

    const bsp_display_config_t bus = {.max_transfer_sz = BSP_LCD_H_RES * STRIP_ROWS * BSP_LCD_BITS_PER_PIXEL / 8};
    esp_lcd_panel_handle_t panel;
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
    lv_display_t *display = esp_lv_adapter_register_display(&config);
    ESP_RETURN_ON_FALSE(display, false, TAG, "Display buffers");
    lv_display_set_flush_wait_cb(display, wait_for_panel);
    void *strip = heap_caps_aligned_alloc(64, BSP_LCD_H_RES * STRIP_ROWS * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    ESP_RETURN_ON_FALSE(strip, false, TAG, "Rotation buffer");
    rotate_init(display, strip);
    const esp_lv_adapter_draw_bitmap_callbacks_t hook = {.custom_draw_bitmap = draw};
    ESP_RETURN_ON_FALSE(esp_lv_adapter_set_draw_bitmap_callbacks(display, &hook, NULL) == ESP_OK, false, TAG, "Draw hook");
    lv_display_add_event_cb(display, align_area, LV_EVENT_INVALIDATE_AREA, NULL);

    const bsp_display_cfg_t orientation = {.touch_flags = {.mirror_x = 1, .mirror_y = 1}};
    esp_lcd_touch_handle_t touch;
    ESP_RETURN_ON_FALSE(bsp_touch_new(&orientation, &touch) == ESP_OK, false, TAG, "Touch");
    const esp_lv_adapter_touch_config_t touch_config = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, touch);
    ESP_RETURN_ON_FALSE(esp_lv_adapter_register_touch(&touch_config), false, TAG, "Touch input");
    return esp_lv_adapter_start() == ESP_OK;
}
