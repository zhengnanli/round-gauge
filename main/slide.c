#include "slide.h"
#include <string.h>
#include "display.h"
#include "face.h"
#include "src/core/lv_obj_draw_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

#define FULL_MS 200 // for the whole width

static lv_obj_t *stage, *from, *to; // stage: takes the touches during the slide
static lv_draw_buf_t *pictures[2];  // as the panel wants them: turned, with the high byte first
static lv_display_rotation_t rotation;
static int side, offset; // side: where the next screen waits, -1 (left, above) or 1
static bool vertical, active, finishing;
static int frames;
static uint32_t began;

// The notes and the link state, which lie over all faces. As in lv_snapshot_take_to_draw_buf(), which would clear the picture.
static void add_top_layer(lv_draw_buf_t *picture)
{
    lv_display_t *d = lv_display_get_default(), *refreshing = lv_refr_get_disp_refreshing();
    lv_layer_t layer, *head = d->layer_head;
    lv_layer_init(&layer);
    layer.draw_buf = picture;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer.buf_area = layer._clip_area = layer.phy_clip_area = (lv_area_t){0, 0, SIZE - 1, SIZE - 1};
    d->layer_head = &layer;
    lv_refr_set_disp_refreshing(d);
    lv_obj_redraw(&layer, lv_layer_top());
    while (layer.draw_task_head) lv_draw_dispatch_wait_for_request(), lv_draw_dispatch();
    d->layer_head = head;
    lv_refr_set_disp_refreshing(refreshing);
}

static uint16_t *row(int picture, int y) { return (uint16_t *)(pictures[picture]->data + y * pictures[picture]->header.stride); }

static void swap(uint16_t *a, uint16_t *b)
{
    const uint16_t was = *a;
    *a = *b, *b = was;
}

// In its own memory, as rotate_strip() does it with a strip
static void turn(int p)
{
    if (rotation == LV_DISPLAY_ROTATION_90 || rotation == LV_DISPLAY_ROTATION_270) {
        // Rows become columns, in blocks that fit the cache
        for (int top = 0; top < SIZE; top += 16)
            for (int left = 0; left <= top; left += 16)
                for (int y = top; y < LV_MIN(top + 16, SIZE); y++)
                    for (int x = left; x < LV_MIN(left + 16, y); x++) swap(row(p, y) + x, row(p, x) + y);
    }
    if (rotation == LV_DISPLAY_ROTATION_90 || rotation == LV_DISPLAY_ROTATION_180) // the last row first
        for (int y = 0; y < SIZE / 2; y++)
            for (uint16_t *a = row(p, y), *b = row(p, SIZE - 1 - y), *end = a + SIZE; a < end;) swap(a++, b++);
    if (rotation == LV_DISPLAY_ROTATION_270 || rotation == LV_DISPLAY_ROTATION_180) // the last column first
        for (int y = 0; y < SIZE; y++)
            for (uint16_t *a = row(p, y), *b = a + SIZE - 1; a < b;) swap(a++, b--);
    for (int y = 0; y < SIZE; y++)
        for (uint16_t *a = row(p, y), *end = a + SIZE; a < end; a++) *a = __builtin_bswap16(*a);
}

// Rows of the glass, with the first picture moved by the offset and the second beside it
static void draw_rows(uint16_t *out, int top, int bottom)
{
    const bool quarter = rotation == LV_DISPLAY_ROTATION_90 || rotation == LV_DISPLAY_ROTATION_270;
    const int sign = rotation == LV_DISPLAY_ROTATION_180 || rotation == (vertical ? LV_DISPLAY_ROTATION_270 : LV_DISPLAY_ROTATION_90) ? -1 : 1;
    const int first = sign * offset, second = first + sign * side * SIZE; // where the pictures begin
    for (int y = top; y < bottom; y++, out += SIZE) {
        if (quarter != vertical) { // the pictures are one above the other on the panel
            const bool in_first = y >= first && y < first + SIZE;
            memcpy(out, row(!in_first, y - (in_first ? first : second)), SIZE * 2);
        } else {
            const int left = LV_MIN(first, second), cut = left + SIZE; // the left picture ends at the cut
            memcpy(out, row(first > second, y) - left, cut * 2);
            memcpy(out + cut, row(first < second, y), (SIZE - cut) * 2);
        }
    }
}

static void place(int x)
{
    if (x == offset && frames) return;
    offset = x;
    frames++;
    display_frame(draw_rows);
}

static void on_step(void *var, int32_t x) { (void)var; place(x); }

static void leave(void)
{
#ifdef ESP_PLATFORM
    ESP_LOGI("slide", "%d frames in %u ms", frames, (unsigned)lv_tick_elaps(began));
#endif
    active = false;
    lv_display_enable_invalidation(lv_display_get_default(), true);
    lv_screen_load(finishing ? to : from);
}

static void on_done(lv_anim_t *a) { (void)a; leave(); }

lv_obj_t *slide_create(void)
{
    stage = lv_obj_create(NULL);
    lv_obj_remove_flag(stage, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(stage, lv_color_black(), 0);
    for (int i = 0; i < 2; i++) pictures[i] = lv_draw_buf_create(SIZE, SIZE, LV_COLOR_FORMAT_RGB565, 0);
    return stage;
}

void slide_begin(lv_obj_t *a, lv_obj_t *b, slide_way_t way)
{
    slide_stop();
    from = a, to = b, side = way == SLIDE_LEFT || way == SLIDE_UP ? 1 : -1, vertical = way >= SLIDE_UP;
    finishing = true;
    for (int i = 0; i < 2; i++)
        if (!pictures[i] || lv_snapshot_take_to_draw_buf(i ? to : from, LV_COLOR_FORMAT_RGB565, pictures[i]) != LV_RESULT_OK) {
            lv_screen_load(to); // no memory: change without the slide
            return;
        }
    lv_display_t *d = lv_display_get_default();
    rotation = lv_display_get_rotation(d);
    for (int i = 0; i < 2; i++) add_top_layer(pictures[i]), turn(i);
    active = true;
    frames = 0, began = lv_tick_get();
    lv_screen_load(stage);
    lv_inv_area(d, NULL); // LVGL draws nothing until the end
    lv_display_enable_invalidation(d, false);
    place(0);
}

void slide_to(int x)
{
    if (active) place(side > 0 ? LV_CLAMP(-SIZE, x, 0) : LV_CLAMP(0, x, SIZE));
}

void slide_end(bool finish)
{
    if (!active) return;
    finishing = finish;
    const int target = finish ? -side * SIZE : 0;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, stage);
    lv_anim_set_exec_cb(&a, on_step);
    lv_anim_set_values(&a, offset, target);
    lv_anim_set_duration(&a, LV_MAX(60, FULL_MS * LV_ABS(target - offset) / SIZE));
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, on_done);
    lv_anim_start(&a);
}

void slide_stop(void)
{
    if (!active) return;
    lv_anim_delete(stage, on_step);
    leave();
}

bool slide_active(void) { return active; }
