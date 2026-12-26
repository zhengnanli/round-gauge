#include "gunzip.h"
#include <stdbool.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "miniz.h" // in the ROM of the chip
#else
#include <zlib.h>
#endif

#define MAX_PLAIN (3 * 1024 * 1024)

uint8_t *gunzip(const uint8_t *data, size_t size, size_t *out_size)
{
    if (size < 18 || data[0] != 0x1F || data[1] != 0x8B || data[2] != 8) return NULL;
    const uint8_t *tail = data + size - 4;
    size_t plain = tail[0] | tail[1] << 8 | tail[2] << 16 | (size_t)tail[3] << 24;
    if (plain > MAX_PLAIN) return NULL;
    uint8_t *out = malloc(plain + 1);
    if (!out) return NULL;
#ifdef ESP_PLATFORM
    size_t at = 10, flags = data[3];
    if (flags & 4) at += 2 + (data[10] | data[11] << 8);
    for (int text = 8; text <= 16; text *= 2) // file name, comment
        if (flags & text) {
            while (at < size && data[at]) at++;
            at++;
        }
    if (flags & 2) at += 2;
    tinfl_decompressor *state = malloc(sizeof *state);
    bool ok = state && at < size - 8;
    if (ok) {
        size_t in = size - 8 - at, done = plain;
        tinfl_init(state);
        ok = tinfl_decompress(state, data + at, &in, out, out, &done, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF) == TINFL_STATUS_DONE && done == plain;
    }
    free(state);
#else
    z_stream z = {.next_in = (uint8_t *)data, .avail_in = size, .next_out = out, .avail_out = plain + 1};
    int ok = inflateInit2(&z, 31) == Z_OK;
    if (ok) ok = inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == plain, inflateEnd(&z);
#endif
    if (!ok) {
        free(out);
        return NULL;
    }
    *out_size = plain;
    return out;
}
