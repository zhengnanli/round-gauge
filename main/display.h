#pragma once
#include <stdbool.h>

// Start the panel, touch and LVGL. Call before Bluetooth starts, so that the
// draw buffers get their internal memory.
bool display_start(void);

// Print the pixels that the panel gets, for tools/screenshot.py.
void display_dump(void);
bool display_dumping(void); // the map waits, because USB would lose rows

#define DISPLAY_STRIP_ROWS 20 // LVGL draws the glass in strips of so many rows

// To send a picture without LVGL. All of it with the display locked.
typedef struct { uint16_t *pixels; int left, right, top, bottom; } display_strip_t; // packed; right and bottom are after the last. left and right are even
bool display_direct(void);                      // false: the glass is turned by a quarter, only LVGL's way works
void display_strip(int i, display_strip_t *s);  // the memory and the rows of a strip, from the top of the panel. It is free when i - 2 was sent
void display_strip_pack(display_strip_t *s);       // turns it, and puts the bytes in the order of the panel. Needs the space up to a multiple of 16 bytes
void display_strip_wait(int i);                     // before it is sent: until the panel has shown the old rows there
void display_strip_send(const display_strip_t *s); // in their order; waits until the one before is on the panel

// Send a whole picture in the same way. With the display locked.
// draw() makes rows of the glass, not turned, with the high byte of each pixel first.
void display_frame(void (*draw)(uint16_t *pixels, int top, int bottom));
