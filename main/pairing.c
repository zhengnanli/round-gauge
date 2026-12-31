#include "pairing.h"
#include <string.h>

#define ANSWER_S 30 // so long the question stays on the glass
#define STRANGER_S 5 // the gauge has one place for a phone: one that may not use it must not keep it
#define REFUSED_S 2 // it hears of it, and goes by itself

void pairing_connected(pairing_t *p, bool yes)
{
    p->connected = yes;
    p->current = -1;
    p->refused = p->asking = false;
    p->seconds = 0;
}

static int find(const phones_t *all, const uint8_t *key)
{
    for (int i = 0; i < all->count; i++) if (!memcmp(all->list[i].key, key, PHONE_KEY)) return i;
    return -1;
}

static pair_answer_t refuse(pairing_t *p, pair_answer_t why)
{
    p->refused = true;
    p->asking = false;
    p->current = -1;
    p->seconds = 0;
    return why;
}

pair_answer_t pairing_message(pairing_t *p, const uint8_t *data, size_t size)
{
    if (size < 1 + PHONE_KEY || p->refused) return refuse(p, PAIR_NO);
    phone_t phone = {0};
    memcpy(phone.key, data + 1, PHONE_KEY);
    for (size_t i = 0; i < sizeof phone.name - 1 && 1 + PHONE_KEY + i < size && data[1 + PHONE_KEY + i]; i++) {
        const char c = data[1 + PHONE_KEY + i];
        phone.name[i] = c >= ' ' && c < 127 ? c : '?'; // the font has ASCII only
    }
    if (!phone.name[0]) strcpy(phone.name, "Phone");
    const int i = find(&p->phones, phone.key);
    if (i >= 0) {
        if (strcmp(p->phones.list[i].name, phone.name)) p->phones.list[i] = phone, p->changed = true;
        p->current = i;
        p->asking = false;
        return PAIR_YES;
    }
    if (!data[0]) return refuse(p, PAIR_NO);
    if (p->phones.count && !(p->open && p->phones.count < PHONES_MOST)) return refuse(p, PAIR_CLOSED);
    if (!p->asking || memcmp(p->guest.key, phone.key, PHONE_KEY)) p->seconds = 0;
    p->guest = phone;
    p->asking = true;
    p->current = -1;
    return PAIR_WAIT;
}

bool pairing_allowed(const pairing_t *p)
{
    return p->connected && (p->current >= 0 || (!p->phones.count && !p->refused && !p->asking));
}

bool pairing_answer(pairing_t *p, bool yes)
{
    if (!p->asking) return false;
    if (!yes || p->phones.count >= PHONES_MOST) {
        refuse(p, PAIR_NO);
        return true;
    }
    p->current = p->phones.count++;
    p->phones.list[p->current] = p->guest;
    p->changed = true;
    p->asking = false;
    return true;
}

bool pairing_remove(pairing_t *p, int i)
{
    if (i < 0 || i >= p->phones.count) return false;
    const bool here = i == p->current;
    p->phones.count--;
    memmove(&p->phones.list[i], &p->phones.list[i + 1], (p->phones.count - i) * sizeof(phone_t));
    memset(&p->phones.list[p->phones.count], 0, sizeof(phone_t)); // its key too
    p->changed = true;
    if (here) refuse(p, PAIR_NO);
    else if (p->current > i) p->current--;
    return here;
}

pairing_tick_t pairing_tick(pairing_t *p)
{
    if (!p->connected || pairing_allowed(p)) {
        p->seconds = 0;
        return PAIRING_FINE;
    }
    p->seconds++;
    if (p->asking) return p->seconds >= ANSWER_S ? PAIRING_TOO_LATE : PAIRING_FINE;
    return p->seconds >= (p->refused ? REFUSED_S : STRANGER_S) ? PAIRING_SEND_AWAY : PAIRING_FINE;
}
