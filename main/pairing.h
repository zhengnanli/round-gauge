#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Which phones may use the gauge. A phone shows the key that it made for itself, and the driver allows it once, on the
// gauge. Until the first one is paired, any phone may send its map: older versions of the apps do not pair.
#define PHONES_MOST 4
#define PHONE_KEY 16

typedef struct { uint8_t key[PHONE_KEY]; char name[24]; } phone_t;
typedef struct { uint8_t count; phone_t list[PHONES_MOST]; } phones_t; // kept while the power is off

// The answer to MAP_PAIR; those after the first are attribute errors of the application
typedef enum {
    PAIR_YES = 0,
    PAIR_WAIT = 0x9A,    // for the driver, who sees the name of the phone on the gauge
    PAIR_NO = 0x9B,      // not paired, or not any more
    PAIR_CLOSED = 0x9C,  // the page "Phones" must be open, with a free place: the gauge has a phone, and must not ask during a drive
} pair_answer_t;

typedef struct {
    phones_t phones;
    bool changed;        // phones, since they were stored
    bool connected;
    int current;         // which one is connected; -1: none of them
    bool refused;        // the connected one
    bool open;           // the page "Phones" is on the glass
    bool asking;         // the driver, about the guest
    phone_t guest;
    int seconds;         // of the question, or with a phone that may not stay
} pairing_t;

#define PAIRING_START {.current = -1}

void pairing_connected(pairing_t *p, bool yes);
// MAP_PAIR: 1 when the driver pairs the phone now, 0 when it was paired before (u8), the key, and the name, ended by a 0
pair_answer_t pairing_message(pairing_t *p, const uint8_t *data, size_t size);
bool pairing_allowed(const pairing_t *p); // may the connected phone send, and get the data of the car?
bool pairing_answer(pairing_t *p, bool yes); // of the driver. False: there was no question any more
bool pairing_remove(pairing_t *p, int i);    // true: this one is connected, and has to go
typedef enum { PAIRING_FINE, PAIRING_TOO_LATE, PAIRING_SEND_AWAY } pairing_tick_t; // TOO_LATE: nobody answered
pairing_tick_t pairing_tick(pairing_t *p);   // once a second
