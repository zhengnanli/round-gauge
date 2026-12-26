#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "gauge.h"

// Serial link over Bluetooth LE to the OBD adapter. Call from one task only.
void ble_link_init(void);              // needs NVS

// Look for the target, or for an adapter named IOS-Vlink when target is NULL.
// Returns true when it was seen. Ends early when *stop becomes true.
bool ble_link_scan(const device_t *target, int timeout_ms, const volatile bool *stop);
// Report all named devices until the time is over or *stop becomes true.
void ble_link_discover(void (*seen)(const device_t *), int timeout_ms, const volatile bool *stop);

typedef enum { CONNECT_OK, CONNECT_FAILED, CONNECT_NOT_OBD } connect_result_t;
connect_result_t ble_link_connect(void); // to the device that the scan saw
void ble_link_disconnect(void);

// Send one ELM327 command and collect the reply up to the '>' prompt.
bool ble_link_command(const char *cmd, char *reply, size_t size, int timeout_ms);
