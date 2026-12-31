// Desktop test of pairing.c: which phones may use the gauge.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "pairing.h"

static pairing_t p = PAIRING_START;

static pair_answer_t says(bool asks, uint8_t key, const char *name)
{
    uint8_t m[1 + PHONE_KEY + 64] = {asks};
    memset(m + 1, key, PHONE_KEY);
    strcpy((char *)m + 1 + PHONE_KEY, name);
    return pairing_message(&p, m, 1 + PHONE_KEY + strlen(name) + 1);
}

static pair_answer_t comes(bool asks, uint8_t key, const char *name)
{
    pairing_connected(&p, false);
    pairing_connected(&p, true);
    return says(asks, key, name);
}

static int ticks(pairing_tick_t until)
{
    for (int i = 1; i < 100; i++) if (pairing_tick(&p) == until) return i;
    return 0;
}

int main(void)
{
    // No phone is paired: one with an older app may use the gauge
    assert(!pairing_allowed(&p));
    pairing_connected(&p, true);
    assert(pairing_allowed(&p) && !ticks(PAIRING_SEND_AWAY));

    // The first one: the question comes on any face, and until the answer the phone has to wait
    assert(comes(true, 1, "Pixel 9") == PAIR_WAIT && p.asking && !strcmp(p.guest.name, "Pixel 9") && !pairing_allowed(&p));
    for (int i = 0; i < 20; i++) pairing_tick(&p);
    assert(says(true, 1, "Pixel 9") == PAIR_WAIT && ticks(PAIRING_TOO_LATE) == 10); // to ask again gives no more time
    assert(pairing_answer(&p, false) && !pairing_allowed(&p) && !p.phones.count);
    assert(says(true, 1, "Pixel 9") == PAIR_NO); // not again and again on the same connection
    assert(ticks(PAIRING_SEND_AWAY) == 2);
    assert(comes(true, 1, "Pixel 9") == PAIR_WAIT && !p.changed);
    assert(pairing_answer(&p, true) && !pairing_answer(&p, true) && pairing_allowed(&p) && p.changed && p.current == 0);

    // It comes back without a question, and with a new name
    p.changed = false;
    assert(comes(false, 1, "Pixel 9") == PAIR_YES && pairing_allowed(&p) && !p.changed && !ticks(PAIRING_SEND_AWAY));
    assert(comes(true, 1, "My \xC3\xA9") == PAIR_YES && p.changed && !strcmp(p.phones.list[0].name, "My ??"));

    // Now strangers must go: an older app, one that was paired, and one that asks during a drive
    pairing_connected(&p, false);
    pairing_connected(&p, true);
    assert(!pairing_allowed(&p) && ticks(PAIRING_SEND_AWAY) == 5);
    assert(comes(false, 2, "iPhone") == PAIR_NO && comes(true, 2, "iPhone") == PAIR_CLOSED && !p.asking);

    // With the page open there is room for three more
    p.open = true;
    for (uint8_t k = 2; k <= 4; k++) assert(comes(true, k, k == 3 ? "" : "iPhone") == PAIR_WAIT && pairing_answer(&p, true) && p.current == k - 1);
    assert(!strcmp(p.phones.list[2].name, "Phone") && comes(true, 5, "iPhone") == PAIR_CLOSED);

    // The question ends with the connection
    assert(comes(false, 3, "Phone") == PAIR_YES && p.current == 2);
    assert(!pairing_remove(&p, 0) && p.current == 1 && pairing_allowed(&p) && p.phones.count == 3); // another one
    assert(comes(true, 1, "Pixel 9") == PAIR_WAIT);
    pairing_connected(&p, false);
    assert(!p.asking && !pairing_answer(&p, true) && p.phones.count == 3);

    // The connected one: it has to go, also when it was the last
    assert(comes(false, 3, "Phone") == PAIR_YES && pairing_remove(&p, p.current) && !pairing_allowed(&p) && ticks(PAIRING_SEND_AWAY) == 2);
    assert(comes(false, 3, "Phone") == PAIR_NO && !pairing_remove(&p, 7) && !pairing_remove(&p, -1));
    assert(comes(false, 2, "iPhone") == PAIR_YES && !pairing_remove(&p, 1) && pairing_remove(&p, 0) && !p.phones.count && !pairing_allowed(&p));
    const phones_t none = {0};
    assert(!memcmp(&none, &p.phones, sizeof none)); // no key is left

    // Not a message of this kind
    pairing_connected(&p, true);
    assert(pairing_message(&p, (const uint8_t[]){1, 2, 3}, 3) == PAIR_NO && pairing_message(&p, NULL, 0) == PAIR_NO);
    // A name without an end, and a long one
    uint8_t m[1 + PHONE_KEY + 40];
    memset(m, 'x', sizeof m);
    pairing_connected(&p, true);
    assert(pairing_message(&p, m, sizeof m) == PAIR_WAIT && strlen(p.guest.name) == sizeof p.guest.name - 1);
    puts("pairing: all checks passed");
}
