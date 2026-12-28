#pragma once
#include <stddef.h>
#include <stdint.h>
#include "gauge.h"

// A show without a car: a simulated drive, and all faces one after the other. Only the task of LVGL calls the first two.
void demo_begin(void);
void demo_tick(gauge_data_t *d); // for each picture: replaces what comes from the car, drives on the map, and takes the next face
#define DEMO_SAYS 32
size_t demo_say(uint8_t out[DEMO_SAYS]); // for the phone, which shows the same drive: see phone_link.h
