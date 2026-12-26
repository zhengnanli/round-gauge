#pragma once
#include "gauge.h"

// Run one session on a connected adapter: set it up, then poll the channels of
// the current face until the link or the engine computer stops answering.
// publish() gets the link state and channel values after each reading.
// It also ends when *stop becomes true.
void obd_session(void (*publish)(const gauge_data_t *), const volatile bool *stop);
