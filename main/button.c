#include "button.h"

#define DEBOUNCE_MS 30
#define DOUBLE_MS 300 // longest gap between the two presses
#define LONG_MS 700

bool button_both(button_state_t b[2], const bool down[2], int *held)
{
    if (!down[0] && !down[1]) *held = 0;
    if (!down[0] || !down[1]) return false;
    b[0] = b[1] = (button_state_t){0};
    return ++*held == 2; // not the first time: it could be noise
}

press_t button_update(button_state_t *b, bool down, int ms)
{
    b->time += ms;
    if (!b->ready) {
        b->ready = !down;
        return PRESS_NONE;
    }
    b->stable = down == b->down ? 0 : b->stable + ms;
    if (b->stable >= DEBOUNCE_MS) {
        b->down = down;
        b->stable = 0;
        b->time = 0;
        if (down || b->long_sent) {
            b->long_sent = false;
            return PRESS_NONE;
        }
        b->waiting = !b->waiting;
        return b->waiting ? PRESS_NONE : PRESS_DOUBLE;
    }
    if (b->down && !b->long_sent && b->time >= LONG_MS) {
        b->long_sent = true;
        b->waiting = false;
        return PRESS_LONG;
    }
    if (!b->down && b->waiting && b->time >= DOUBLE_MS) {
        b->waiting = false;
        return PRESS_SINGLE;
    }
    return PRESS_NONE;
}
