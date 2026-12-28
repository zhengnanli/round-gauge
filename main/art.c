#include "art.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "src/misc/cache/instance/lv_image_cache.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#else
#include <stdio.h>
#endif

#define X(picture, wide, high)                                                                              \
    [ART_##picture] = {.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,             \
                                  .w = wide, .h = high, .stride = wide * 2},                                \
                       .data_size = wide * high * 2},
static lv_image_dsc_t pictures[ART_END] = {ART_PICTURES(X)};
#undef X

static const uint8_t star_pixels[] = {
#embed "assets/star.a8"
};
const lv_image_dsc_t art_star = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = 30, .h = 30, .stride = 30},
    .data_size = sizeof star_pixels,
    .data = star_pixels,
};

const lv_image_dsc_t *art(art_t picture)
{
    // LVGL takes no image without pixels. These are never drawn: art_load() comes before the screen shows.
    if (!pictures[picture].data) pictures[picture].data = star_pixels;
    return &pictures[picture];
}

// LVGL holds its lock here. A read from the flash waits while settings are written.
static void read_pixels(art_t picture, void *pixels)
{
#ifdef ESP_PLATFORM
    static const esp_partition_t *flash;
    if (!flash) flash = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "art");
    const int64_t start = esp_timer_get_time();
    if (!flash || esp_partition_read(flash, (picture - 1) * ART_BYTES, pixels, pictures[picture].data_size) != ESP_OK) {
        ESP_LOGE("art", "No picture %d in the flash", picture);
        memset(pixels, 0, ART_BYTES);
    } else ESP_LOGI("art", "picture %d in %d ms", picture, (int)((esp_timer_get_time() - start) / 1000));
#else
#define X(name, w, h) [ART_##name] = #name,
    static const char *const names[] = {ART_PICTURES(X)};
#undef X
    char path[256];
    snprintf(path, sizeof path, ART_FOLDER "/%s.rgb565", names[picture]);
    FILE *f = fopen(path, "rb");
    assert(f && fread(pixels, 1, ART_BYTES, f) == pictures[picture].data_size);
    fclose(f);
#endif
}

void art_load(art_t picture)
{
    static struct { art_t picture; unsigned used; void *pixels; } slots[ART_SLOTS], *slot;
    static unsigned now;
    // All the memory at the start: later the map has taken it, and a swipe would restart the board
    for (int i = 0; i < ART_SLOTS && !slots[i].pixels; i++)
        if (!(slots[i].pixels = aligned_alloc(64, (ART_BYTES + 63) / 64 * 64))) abort();
    if (picture == ART_NONE) return;
    slot = &slots[0];
    for (int i = 0; i < ART_SLOTS; i++) {
        if (slots[i].picture == picture) {
            slots[i].used = ++now;
            return;
        }
        if (slots[i].used < slot->used) slot = &slots[i];
    }
    if (slot->picture) {
        pictures[slot->picture].data = NULL;
        lv_image_cache_drop(&pictures[slot->picture]);
    }
    read_pixels(picture, slot->pixels);
    pictures[picture].data = slot->pixels;
    slot->picture = picture;
    slot->used = ++now;
}
