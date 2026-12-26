#pragma once
#include <stdbool.h>
#include "gauge.h"

// Turns the level of a push button into single, double and long presses.
typedef struct {
    bool ready;         // seen released: a button held during start does not count
    bool down, long_sent, waiting; // waiting: one press done, a second may follow
    int stable;         // ms since the level changed
    int time;           // ms since the last press or release
} button_state_t;

press_t button_update(button_state_t *b, bool down, int ms); // call every few ms
