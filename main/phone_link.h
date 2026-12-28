#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The Bluetooth service that the phone writes map messages to. The first byte of a write
// is the type with two flags: 0x40 first part, 0x80 last part. Small messages have both
// and may come between the parts of a large one. The first of several parts starts with
// the size of the whole message (u32, little endian).
typedef struct { uint8_t type; uint32_t size; uint8_t *data; } phone_message_t; // type 0: the phone has gone

void phone_link_setup(void);                             // before the Bluetooth host starts
void phone_link_advertise(void);                         // after it has started
bool phone_link_receive(phone_message_t *m, int wait_ms); // then free(m->data)
bool phone_link_connected(void);
// To the phone, when it listens: a type, then data. 1: car data (main.c), 2: the driver wants a gas station. 3: the units, chosen on the gauge (as MAP_UNITS).
// 4: the name of the theme, chosen on the gauge. 5: the demo. Once a second 1, then the part of its route
// that is done (u16, 65535: all) the speed (u16, cm/s), the seconds until it starts (u8), and the name of the theme: the phone shows the same drive. At its end 0: then the phone sends all again.
void phone_link_send(const uint8_t *data, size_t size);
void phone_link_inject(uint8_t type, const uint8_t *data, size_t size); // for the demo, and for tests over USB. It hides what the phone says of its drive for 3 s; type 0 ends that
