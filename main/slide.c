#include "slide.h"
#include "face.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

#define FULL_MS 200 // for the whole width

static lv_obj_t *stage, *images[2], *from, *to;
static lv_draw_buf_t *pictures[2];
static int side, offset; // side: where the next screen waits, -1 or 1
static bool active, finishing;
static int frames;
static uint32_t began;

static void place(int x)
{
    offset = x;
    lv_obj_set_x(images[0], x);
    lv_obj_set_x(images[1], x + side * SIZE);
}

static void on_step(void *var, int32_t x) { (void)var; place(x); }

static void leave(void)
{
#ifdef ESP_PLATFORM
    ESP_LOGI("slide", "%d frames in %u ms", frames, (unsigned)lv_tick_elaps(began));
#endif
    active = false;
    lv_screen_load(finishing ? to : from);
}

static void on_done(lv_anim_t *a) { (void)a; leave(); }
static void on_frame(lv_event_t *e) { (void)e; frames++; }

lv_obj_t *slide_create(void)
{
    stage = lv_obj_create(NULL);
    lv_obj_remove_flag(stage, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(stage, lv_color_black(), 0);
    for (int i = 0; i < 2; i++) {
        pictures[i] = lv_draw_buf_create(SIZE, SIZE, LV_COLOR_FORMAT_RGB565, 0);
        images[i] = lv_image_create(stage);
    }
    lv_display_add_event_cb(lv_display_get_default(), on_frame, LV_EVENT_REFR_READY, NULL);
    return stage;
}

void slide_begin(lv_obj_t *a, lv_obj_t *b, bool left)
{
    slide_stop();
    from = a, to = b, side = left ? 1 : -1;
    finishing = true;
    for (int i = 0; i < 2; i++)
        if (!pictures[i] || lv_snapshot_take_to_draw_buf(i ? to : from, LV_COLOR_FORMAT_RGB565, pictures[i]) != LV_RESULT_OK) {
            lv_screen_load(to); // no memory: change without the slide
            return;
        }
    for (int i = 0; i < 2; i++) lv_image_set_src(images[i], pictures[i]);
    active = true;
    frames = 0, began = lv_tick_get();
    place(0);
    lv_screen_load(stage);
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
