#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "map.h"
#include "pairing.h"
#include "sprint.h"

typedef enum { LINK_SCANNING, LINK_CONNECTING, LINK_NOT_OBD, LINK_NO_ECU, LINK_LIVE } link_state_t;

typedef enum {
    CH_SPEED,       // km/h
    CH_RPM,
    CH_BOOST,       // kPa, manifold pressure minus barometric pressure
    CH_COOLANT,     // deg C
    CH_VOLTS,
    CH_GEAR,
    CH_FUEL,        // %
    CH_INTAKE,      // deg C
    CH_TIMING,      // deg of ignition advance
    CH_THROTTLE,    // %
    CH_AIRFLOW,     // g/s
    CH_TRANS,       // deg C
    CH_TIRE_FL,     // kPa
    CH_TIRE_FR,
    CH_TIRE_RL,
    CH_TIRE_RR,
    CH_COUNT,
    CH_LEVER = CH_COUNT // gauge_data_t.lever: no number, so it is not in v[]
} channel_t;

#define BIT_OF(ch) (1u << (ch))

// One snapshot of the car. A reading that is missing is NAN.
typedef struct {
    link_state_t link;
    float v[CH_COUNT];
    char lever;                 // of the gears: P, R, N or D; 0: not known
    float g_right, g_forward;   // acceleration of the car, in g
    float felt_right, felt_up;  // the same sensor with gravity, in the axes of the picture: 0 and 1 g at rest
    int up_side;    // quarter turns clockwise that put the picture upright; -1: not known
    int hour, minute, second;   // hour is -1 when the clock is not set
    int year, month, day;       // year is 0 when the date is not set
    bool located;               // the phone sends the position now
    double latitude, longitude;
    float gps_speed;            // km/h
    int limit;                  // speed limit of the road, km/h; 0: not known
    sprint_t sprint;
} gauge_data_t;

// A Bluetooth device near the board.
typedef struct {
    uint8_t type, addr[6];
    int8_t rssi;
    bool obd;       // looks like an OBD adapter
    char name[24];
} device_t;

typedef enum { PAGE_FACES, PAGE_SETTINGS, PAGE_BLUETOOTH, PAGE_PHONES } page_t;

// How the picture is turned: 0 to 3 quarter turns clockwise, or by gravity.
#define ROTATION_AUTO 4

// All values stay metric; the faces convert them when us_units is set.
void gauge_ui_create(int face, bool us_units, int rotation);
void gauge_ui_open(page_t page);
void gauge_ui_set_units(bool us);
bool gauge_ui_us(void);

typedef enum { BUTTON_BOOT, BUTTON_PWR, BUTTONS } button_id_t;
typedef enum { PRESS_NONE, PRESS_SINGLE, PRESS_DOUBLE, PRESS_LONG } press_t;
// BOOT: next face, units, reconnect. PWR: screen on and off, brightness.
// Both at the same time: the demo (demo.h) on and off.
void gauge_ui_press(button_id_t button, press_t press);
#define BRIGHTNESS_MIN 5 // percent
void gauge_ui_set_brightness(int percent);
int gauge_ui_brightness(void);
void gauge_ui_set_rotation(int rotation);
int gauge_ui_rotation(void);
void gauge_ui_show(int face);           // wraps around at both ends
bool gauge_ui_next(void);               // slides to the next face; false: not now, the driver does something else
void gauge_ui_demo(bool on);            // shows the map first, and at the end the face from before
void gauge_ui_count(int seconds);       // a large number over all; 0: none
int gauge_ui_face(void);
uint32_t gauge_ui_channels(void);       // BIT_OF() each channel on the current face
void gauge_ui_update(const gauge_data_t *d);

// The picture for the map face; NULL: no position yet. The pixels must stay until the next call.
void face_map_show(map_frame_t frame, const map_info_t *info);
bool gauge_ui_map_visible(void);
int gauge_ui_map_style(void);
void gauge_ui_set_map_style(int style); // map_style_t; a tap on the map takes the next

// A note over the face. An empty title ends one of that kind. The phone sends the first four (MAP_NOTE).
typedef enum { NOTE_ARRIVED = 1, NOTE_AREA, NOTE_MUSIC, NOTE_CALL, NOTE_FUEL, NOTE_VOLTS, NOTE_TIRE, NOTE_HOT } note_t;
void gauge_ui_note(note_t kind, const char *title, const char *detail);

// The user interface calls these. main.c implements them, and sim/ for the desktop.
void app_zero_g(void);
void app_units_changed(bool us);
void app_rotation_changed(int rotation);    // the setting
void app_turned(int quarters);              // the picture
void app_scan(bool on);                     // look for devices near the board
bool app_scanning(void);
int app_devices(device_t *out, int max);    // what the scan found, in a fixed order
bool app_paired(device_t *out);             // false: no adapter chosen yet
void app_pair(const device_t *d);
void app_forget(void);
void app_reconnect(void);
void app_phones(pairing_t *out);            // the phones that may use the gauge
void app_phones_page(bool open);            // while it is open, one more phone may ask
void app_phone_answer(bool yes);            // to the one that asks
void app_phone_unpair(int i);
void app_find_gas(void);                    // the phone starts the way to the nearest gas station
void app_map_style_changed(int style);
bool app_map_direct(bool signs); // the map has changed, or the signs over it. True: it goes to the panel without LVGL
bool gauge_ui_map_alone(void); // on the glass, with nothing over it
void app_map_paint(uint16_t *pixels, int stride, int left, int right, int top, int bottom); // calls map_paint() for each part
bool app_paint(void (*paint)(uint16_t *pixels, int stride, int left, int right, int top, int bottom)); // the whole glass now. False: only LVGL can do it
void app_brightness_changed(int percent);   // set the panel
