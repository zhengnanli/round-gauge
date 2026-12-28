#include "fetch.h"
#include <stdlib.h>
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/gdma.h"
#include "hal/dma_types.h"
#include "hal/gdma_channel.h"

struct fetch {
    dma_descriptor_t rows[FETCH_ROWS], all;
    gdma_channel_handle_t out, in;
};

fetch_t *fetch_new(void)
{
    fetch_t *f = heap_caps_calloc(1, sizeof *f, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (!f) abort();
    const gdma_channel_alloc_config_t channel = {0};
    ESP_ERROR_CHECK(gdma_new_ahb_channel(&channel, &f->out, &f->in));
    const gdma_trigger_t memory = GDMA_MAKE_TRIGGER(GDMA_TRIG_PERIPH_M2M, 0);
    uint32_t ids = 0;
    ESP_ERROR_CHECK(gdma_get_free_m2m_trig_id_mask(f->out, &ids));
    gdma_trigger_t trigger = memory;
    trigger.instance_id = 31 - __builtin_clz(ids); // the last free one: the first is that of the display, which starts later
    ESP_LOGI("fetch", "DMA for the map: %d of %x", trigger.instance_id, (unsigned)ids);
    ESP_ERROR_CHECK(gdma_connect(f->in, trigger));
    ESP_ERROR_CHECK(gdma_connect(f->out, trigger));
    const gdma_strategy_config_t strategy = {0};
    ESP_ERROR_CHECK(gdma_apply_strategy(f->in, &strategy));
    ESP_ERROR_CHECK(gdma_apply_strategy(f->out, &strategy));
    const gdma_transfer_config_t transfer = {.max_data_burst_size = 64, .access_ext_mem = true};
    ESP_ERROR_CHECK(gdma_config_transfer(f->out, &transfer));
    ESP_ERROR_CHECK(gdma_config_transfer(f->in, &transfer));
    return f;
}

void IRAM_ATTR fetch_start(fetch_t *f, uint16_t *to, const uint16_t *from, int stride, int width, int height)
{
    const int bytes = width * 2;
    for (int i = 0; i < height; i++, from += stride) {
        dma_descriptor_t *d = &f->rows[i];
        d->dw0.size = bytes, d->dw0.length = bytes, d->dw0.suc_eof = i == height - 1, d->dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
        d->buffer = (void *)from;
        d->next = i == height - 1 ? NULL : d + 1;
    }
    f->all.dw0.size = bytes * height, f->all.dw0.length = 0, f->all.dw0.suc_eof = 0, f->all.dw0.owner = DMA_DESCRIPTOR_BUFFER_OWNER_DMA;
    f->all.buffer = to, f->all.next = NULL;
    __asm__ volatile("memw");
    gdma_start(f->in, (intptr_t)&f->all);
    gdma_start(f->out, (intptr_t)f->rows);
}

void IRAM_ATTR fetch_wait(fetch_t *f)
{
    // A few microseconds, shorter than an interrupt
    const volatile dma_descriptor_t *all = &f->all;
    while (all->dw0.owner == DMA_DESCRIPTOR_BUFFER_OWNER_DMA) {}
}

void fetch_ready(void *pixels, int size) { ESP_ERROR_CHECK_WITHOUT_ABORT(esp_cache_msync(pixels, size, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)); }
