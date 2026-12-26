#include "rotate.h"

static lv_display_t *display;
static uint8_t *strip;

void rotate_init(lv_display_t *d, void *buffer)
{
    display = d;
    strip = buffer;
}

// LVGL counts its rotation the other way. It also turns the touch points.
void rotate_set(int quarters) { lv_display_set_rotation(display, (lv_display_rotation_t)((4 - quarters) % 4)); }

// LVGL waits for the previous strip before it sends the next, so one buffer is enough.
const uint8_t *rotate_strip(lv_area_t *area, const uint8_t *pixels)
{
    lv_display_rotation_t rotation = lv_display_get_rotation(display);
    if (rotation == LV_DISPLAY_ROTATION_0) return pixels;
    int32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
    lv_display_rotate_area(display, area);
    if (rotation == LV_DISPLAY_ROTATION_180 && w * h % 2 == 0) { // LVGL needs ten times as long
        const uint32_t *from = (const uint32_t *)pixels, *end = from + w * h / 2;
        for (uint32_t *to = (uint32_t *)strip + w * h / 2; from < end; from++) *--to = *from >> 16 | *from << 16;
        return strip;
    }
    lv_draw_sw_rotate(pixels, strip, w, h, w * 2, lv_area_get_width(area) * 2, rotation, LV_COLOR_FORMAT_RGB565);
    return strip;
}
