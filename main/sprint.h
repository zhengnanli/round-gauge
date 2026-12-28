#pragma once
#include <stdbool.h>

// Times 0 to 60 mph (or 0 to 100 km/h), and measures the way to a stop from the same speed.
typedef enum { SPRINT_WAIT, SPRINT_READY, SPRINT_RUN, SPRINT_DONE, SPRINT_BRAKE, SPRINT_STOPPED } sprint_state_t;
typedef struct { float seconds, meters; } sprint_result_t; // NAN: none
typedef struct {
    sprint_state_t state;
    float running;              // seconds since the start, during a run
    sprint_result_t last, best;
} sprint_t;

void sprint_reset(sprint_t *s, sprint_result_t best);
// kmh: NAN when the car does not answer. forward: g. target: km/h. Returns true when there is a new best.
bool sprint_tick(sprint_t *s, float kmh, float forward, unsigned ms, float target);
