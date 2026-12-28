#include "gunzip.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "miniz.h" // in the ROM of the chip
#else
#include <zlib.h>
#endif

#define WINDOW 32768 // the format looks back this far

struct gunzip {
    size_t (*more)(void *from, const uint8_t **data);
    void *from;
    const uint8_t *in;
    size_t in_size;
    size_t at, ready; // the unpacked bytes that nobody took yet end before window[at]
    bool ended, damaged;
#ifdef ESP_PLATFORM
    bool begun;
    tinfl_decompressor state;
#else
    z_stream state;
#endif
    uint8_t window[WINDOW];
};

gunzip_t *gunzip_new(size_t (*more)(void *from, const uint8_t **data), void *from)
{
    gunzip_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->more = more, g->from = from;
#ifdef ESP_PLATFORM
    tinfl_init(&g->state);
#else
    if (inflateInit2(&g->state, 31) != Z_OK) {
        free(g);
        return NULL;
    }
#endif
    return g;
}

#ifdef ESP_PLATFORM
// The size of what comes before the packed data; 0: damaged
static size_t header(const uint8_t *data, size_t size)
{
    if (size < 18 || data[0] != 0x1F || data[1] != 0x8B || data[2] != 8) return 0;
    size_t at = 10, flags = data[3];
    if (flags & 4) at += 2 + (data[10] | data[11] << 8);
    for (int text = 8; text <= 16; text *= 2) // file name, comment
        if (flags & text) {
            while (at < size && data[at]) at++;
            at++;
        }
    if (flags & 2) at += 2;
    return at < size ? at : 0;
}
#endif

// Fills the window up to its end. False: damaged, or no more data.
static bool step(gunzip_t *g)
{
    if (g->in_size == 0) g->in_size = g->more(g->from, &g->in);
    if (g->in_size == 0) return false;
    size_t used = g->in_size, made = WINDOW - g->at;
#ifdef ESP_PLATFORM
    if (!g->begun) {
        const size_t skip = header(g->in, g->in_size);
        if (!skip) return false;
        g->begun = true, g->in += skip, used = g->in_size -= skip;
    }
    const tinfl_status status = tinfl_decompress(&g->state, g->in, &used, g->window, g->window + g->at, &made, TINFL_FLAG_HAS_MORE_INPUT);
    if (status < TINFL_STATUS_DONE) return false;
    g->ended = status == TINFL_STATUS_DONE;
#else
    g->state.next_in = (uint8_t *)g->in, g->state.avail_in = used, g->state.next_out = g->window + g->at, g->state.avail_out = made;
    const int status = inflate(&g->state, Z_NO_FLUSH);
    if (status != Z_OK && status != Z_STREAM_END) return false;
    used -= g->state.avail_in, made -= g->state.avail_out;
    g->ended = status == Z_STREAM_END;
#endif
    g->in += used, g->in_size -= used;
    g->ready = made, g->at = (g->at + made) % WINDOW;
    return true;
}

size_t gunzip_read(gunzip_t *g, uint8_t *out, size_t size)
{
    size_t done = 0;
    while (done < size) {
        if (g->ready == 0) {
            if (g->ended) break;
            if (!step(g)) {
                g->ended = g->damaged = true;
                break;
            }
            continue;
        }
        const size_t n = g->ready < size - done ? g->ready : size - done, end = g->at ? g->at : WINDOW;
        memcpy(out + done, g->window + end - g->ready, n);
        g->ready -= n, done += n;
    }
    return done;
}

bool gunzip_complete(const gunzip_t *g) { return g->ended && !g->damaged && g->ready == 0; }

void gunzip_free(gunzip_t *g)
{
#ifndef ESP_PLATFORM
    if (g) inflateEnd(&g->state);
#endif
    free(g);
}
