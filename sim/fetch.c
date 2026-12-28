// In the simulator: a plain copy
#include "fetch.h"
#include <stdlib.h>
#include <string.h>
struct fetch { int none; };
fetch_t *fetch_new(void) { return calloc(1, sizeof(fetch_t)); }
void fetch_start(fetch_t *f, uint16_t *to, const uint16_t *from, int stride, int width, int height)
{
    (void)f;
    for (int y = 0; y < height; y++) memcpy(to + y * width, from + y * stride, width * 2);
}
void fetch_wait(fetch_t *f) { (void)f; }
void fetch_ready(void *pixels, int size) { (void)pixels, (void)size; }
