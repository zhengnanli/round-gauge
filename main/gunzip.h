#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Unpacks gzip data step by step, with 32 KB of memory for what came last.
// more() gives the next packed bytes, which stay until the next call; 0: no more.
typedef struct gunzip gunzip_t;
gunzip_t *gunzip_new(size_t (*more)(void *from, const uint8_t **data), void *from); // NULL: no memory
size_t gunzip_read(gunzip_t *g, uint8_t *out, size_t size);                         // less than size: the end, or damaged
bool gunzip_complete(const gunzip_t *g);                                            // the end came as it should
void gunzip_free(gunzip_t *g);
