// Copies a part of a picture from the slow external memory into internal memory, while the processor does something else.
#pragma once
#include <stdint.h>

typedef struct fetch fetch_t;
fetch_t *fetch_new(void); // each has its own DMA channel
// width x height pixels, packed into to. width is even, height at most FETCH_ROWS. The one before must be over.
void fetch_start(fetch_t *f, uint16_t *to, const uint16_t *from, int stride, int width, int height);
void fetch_wait(fetch_t *f);
void fetch_ready(void *pixels, int size); // after the processor wrote a picture: moves it from the cache to the memory
#define FETCH_ROWS 32
