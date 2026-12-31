#pragma once
#include <stdbool.h>
#include "gauge.h"

// Run one session on a connected adapter: set it up, then poll the channels of
// the current face until the link or the engine computer stops answering.
// publish() gets the link state and channel values after each reading.
// It also ends when *stop becomes true.
void obd_session(void (*publish)(const gauge_data_t *), const volatile bool *stop);

// Ask the car something else during the session, and print the replies as they come: "726 22C150 22C154", first the module.
// False: another question is open, or the service is not one of those that only read (01, 09, 22)
bool obd_ask(const char *question);
