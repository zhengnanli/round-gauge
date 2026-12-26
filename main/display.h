#pragma once
#include <stdbool.h>

// Start the panel, touch and LVGL. Call before Bluetooth starts, so that the
// draw buffers get their internal memory.
bool display_start(void);

// Print the pixels that the panel gets, for tools/screenshot.py.
void display_dump(void);
bool display_dumping(void); // the map waits, because USB would lose rows
