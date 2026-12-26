#pragma once
#include <stddef.h>
#include <stdint.h>

uint8_t *gunzip(const uint8_t *data, size_t size, size_t *out_size); // NULL: damaged, or no memory. The caller frees it.
