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

// Both buttons at the same time: true once, and then neither of them counts as pressed until it is released. Before button_update().
bool button_both(button_state_t b[2], const bool down[2], int *held); // held: starts with 0
press_t button_update(button_state_t *b, bool down, int ms); // call every few ms
