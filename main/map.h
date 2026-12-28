#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The moving map: messages from the phone, map tiles, and drawing.
// Only one task may call these. Colors are RGB565.
#define MAP_SIZE 466
#define MAP_MAX_MESSAGE (48 * 1024 + 64)
#define MAP_ICON 64 // turn arrow, width and height

// The phone sends these. Numbers are little endian.
typedef enum {
    MAP_POSITION = 1, // x, y (i32, 1/16 units), heading (u16, 0.01 degrees), speed (u16, cm/s), cm per 100 units (u16),
                      // and for a demo drive a 1 (u8): the gauge does not remember this position
    MAP_TILE = 2,     // see TileEncoder.java of the phone app
    MAP_TURN = 3,     // meters (u16), then distance, street and arrival, each ended by a 0; empty: no route
    MAP_ARROW = 4,    // MAP_ICON x MAP_ICON alpha values of 4 bits
    MAP_ROAD = 5,     // name of the road under the car
    MAP_ASK = 6,      // x, y (u16) of a tile: the write succeeds if it is on the SD card (answered in phone_link.c)
    MAP_CLOCK = 7,    // hour, minute, second (main.c sets the clock)
    MAP_HOME = 8,     // x, y (i32, 1/16 units) of the home of the driver; empty: none
    MAP_ROUTE = 9,    // the route near the car: x, y (i32, units) of a point, then zigzag varint steps x, y to the next ones; empty: none
    MAP_COLORS = 10,  // MAP_COLORS_COUNT colors (red, green, blue) in the order of map_colors_t, then 1 if the map is light, else 0
} map_message_t;

typedef struct {
    bool position;    // known, now or from the last drive
    float speed;      // km/h, from the phone's GPS; NAN without the phone
    int turn_meters;  // -1: no route
    char distance[24], street[64], arrival[48], road[64];
    uint8_t arrow[MAP_ICON * MAP_ICON]; // 0 to 255
    unsigned arrow_version;
} map_info_t;

typedef enum { MAP_NOTHING, MAP_SAME, MAP_NEW } map_frame_t;
typedef enum { MAP_NIGHT, MAP_VICE, MAP_DAY, MAP_PHONE, MAP_STYLES } map_style_t; // MAP_PHONE: the theme of the phone app
void map_set_style(int style); // any task may call this one

bool map_message(uint8_t type, const uint8_t *data, size_t size); // false: malformed
void map_reset(void);                                             // the phone has gone: back to the last real position
// The last real position, to keep it while the power is off
typedef struct { double x, y; float heading, meters_per_unit; } map_place_t;
bool map_last(map_place_t *place); // false: none yet
void map_set_last(const map_place_t *place);
// The home, kept in the same way
typedef struct { double x, y; bool set; } map_home_t;
map_home_t map_home(void);
void map_set_home(map_home_t home);
// The theme of the phone, kept in the same way. The colors: ground, rim of the roads, car, its rim, ring and track of the
// way to the turn, route, then green, water, building, stream, rail, service, minor, tertiary, secondary, primary, ramp, trunk, motorway
#define MAP_COLORS_COUNT 20
typedef struct { uint16_t colors[MAP_COLORS_COUNT]; bool light, set; } map_colors_t;
const map_colors_t *map_colors(void);
void map_set_colors(const map_colors_t *colors);
const map_info_t *map_info(void);
// The nearest tile that is on the SD card and not in memory. Another task reads it (card_read), then map_add() takes it.
bool map_wanted(int *x, int *y);
bool map_add(const uint8_t *data, size_t tile, size_t names);
// Move on by dt seconds. MAP_NOTHING: there is no position yet. MAP_SAME: the last picture is still right,
// for example at a red light. After MAP_NEW, map_paint() draws; two tasks with
// a raster each may call it at the same time, and the picture is complete when both have returned.
struct raster;
map_frame_t map_begin(float dt);
void map_paint(struct raster *r, uint16_t *pixels);
