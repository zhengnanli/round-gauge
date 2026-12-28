#include "sprint.h"
#include <math.h>

#define START_G 0.08f     // the car moves before its speed signal does: it counts whole km/h
#define FALSE_START 1500  // ms without speed after such a push
#define LONGEST 60000     // ms

// One car at a time
static float before;      // the last reading, and when it came
static unsigned before_ms, start_ms, tick_ms;
static float way, slowest;

void sprint_reset(sprint_t *s, sprint_result_t best)
{
    *s = (sprint_t){SPRINT_WAIT, 0, {NAN, NAN}, best};
    before = NAN, before_ms = tick_ms = 0;
}

static bool better(float *best, float now)
{
    if (!isnan(*best) && now >= *best) return false;
    *best = now;
    return true;
}

bool sprint_tick(sprint_t *s, float kmh, float forward, unsigned ms, float target)
{
    bool record = false;
    const unsigned step = tick_ms ? ms - tick_ms : 0;
    tick_ms = ms;
    if (isnan(kmh)) {
        s->state = SPRINT_WAIT, before = NAN;
        return false;
    }
    const bool fresh = kmh != before;
    switch (s->state) {
    case SPRINT_READY:
        if (forward < START_G && kmh < 1) break;
        s->state = SPRINT_RUN, start_ms = ms;
        break;
    case SPRINT_RUN:
        s->running = (ms - start_ms) / 1000.0f;
        if (kmh >= target && !isnan(before)) {
            // Between the last two readings
            const float part = kmh > before ? (target - before) / (kmh - before) : 1;
            s->last.seconds = (before_ms - start_ms + part * (ms - before_ms)) / 1000.0f;
            record = better(&s->best.seconds, s->last.seconds);
            s->state = SPRINT_DONE;
        } else if (kmh < 1 && (ms - start_ms > FALSE_START)) {
            s->state = SPRINT_READY;
        } else if (ms - start_ms > LONGEST || (fresh && kmh < before - 5)) {
            s->state = SPRINT_WAIT; // the driver has given up
        }
        break;
    case SPRINT_BRAKE:
        way += (kmh + (fresh ? before : kmh)) / 2 / 3.6f * step / 1000;
        if (kmh < slowest) slowest = kmh;
        if (kmh > slowest + 3) { // no stop
            s->state = SPRINT_WAIT;
        } else if (kmh < 1) {
            s->last.meters = way;
            record = better(&s->best.meters, way);
            s->state = SPRINT_STOPPED;
        }
        break;
    default:
        break;
    }
    // A stop from the target speed starts anywhere
    if (s->state != SPRINT_RUN && s->state != SPRINT_BRAKE && !isnan(before) && before >= target && kmh < target)
        s->state = SPRINT_BRAKE, way = 0, slowest = kmh;
    if ((s->state == SPRINT_WAIT || s->state == SPRINT_DONE || s->state == SPRINT_STOPPED) && kmh < 1 && fabsf(forward) < START_G / 2) s->state = SPRINT_READY;
    if (fresh) before = kmh, before_ms = ms;
    return record;
}
