// Desktop test of sprint.c: a car with a constant push, and a speed signal of whole km/h five times a second.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "sprint.h"

static sprint_t s;
static unsigned ms = 1000;
static float speed, shown; // km/h
static int records;

static void drive(float seconds, float push) // m/s2
{
    for (int i = 0; i < seconds * 50; i++, ms += 20) {
        speed = fmaxf(speed + push * 3.6f * 0.02f, 0);
        if (ms % 200 == 0) shown = floorf(speed);
        records += sprint_tick(&s, shown, speed > 0 ? push / 9.81f : 0, ms, 100);
    }
}

int main(void)
{
    sprint_reset(&s, (sprint_result_t){NAN, NAN});
    drive(2, 0);
    assert(s.state == SPRINT_READY);
    drive(8, 5); // 100 km/h after 5.56 s
    assert(s.state == SPRINT_DONE && fabsf(s.last.seconds - 5.56f) < 0.2f && records == 1);
    drive(8, -8); // 48.2 m from 100 km/h
    assert(s.state == SPRINT_READY && fabsf(s.last.meters - 48.2f) < 4 && records == 2);
    // A slower run is no new best
    drive(12, 3);
    assert(fabsf(s.last.seconds - 9.26f) < 0.2f && fabsf(s.best.seconds - 5.56f) < 0.2f && records == 2);
    // Slowing down without a stop does not count
    const float stop = s.last.meters;
    drive(2, -8), drive(1, 3), drive(10, -8);
    assert(s.last.meters == stop && s.state == SPRINT_READY);
    // A push without a start, and a run that is given up
    records += sprint_tick(&s, 0, 0.2f, ms, 100);
    assert(s.state == SPRINT_RUN);
    drive(2, 0);
    assert(s.state == SPRINT_READY);
    drive(3, 5), drive(2, -6);
    assert(s.state != SPRINT_DONE && records == 2);
    // The car stops answering
    sprint_tick(&s, NAN, 0, ms += 20, 100);
    assert(s.state == SPRINT_WAIT);
    puts("sprint: all checks passed");
}
