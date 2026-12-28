#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "gauge.h"

// A log of each drive on the SD card: logs/000012_2026-12-27_18-05.csv, two rows a second while the engine computer answers.
// The oldest ones go when all together are larger than 256 MB, about 280 hours. One task owns these.
#define TRIP_ROW_MS 500
bool trip_open(const char *folder);                    // of the card; false: it cannot be written
void trip_tick(const gauge_data_t *d, unsigned ms);    // call it each TRIP_ROW_MS; ms: since the start of the board
void trip_close(void);
// For tools/get_logs.py: "" lists the logs, "name offset" sends up to 64 KB from there. put() gets one line at a time.
void trip_request(const char *what, void (*put)(const char *line));
