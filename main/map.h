#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The moving map: messages from the phone, map tiles, and drawing.
// Only one task may call these. Colors are RGB565.
#define MAP_SIZE 466
#define MAP_WIDE 640 // the wide picture, see map_wide_paint()
#define MAP_MAX_MESSAGE (48 * 1024 + 64)
#define MAP_ICON 64 // turn arrow, width and height

// The phone sends these. Numbers are little endian.
typedef enum {
    MAP_POSITION = 1, // x, y (i32, 1/16 units), heading (u16, 0.01 degrees), speed (u16, cm/s), cm per 100 units (u16),
                      // and for a demo or a replay (u8): how many times faster it runs than the clock, 0: paused. The gauge does not remember this position
    MAP_TILE = 2,     // see TileEncoder.java of the phone app
    MAP_TURN = 3,     // meters (u16), then distance, street, arrival and exit (map_info_t), each ended by a 0; empty: no route
    MAP_ARROW = 4,    // MAP_ICON x MAP_ICON alpha values of 4 bits
    MAP_ROAD = 5,     // name of the road under the car
    MAP_ASK = 6,      // x, y (u16) of a tile: the write succeeds if it is on the SD card (answered in phone_link.c)
    MAP_CLOCK = 7,    // hour, minute, second (main.c sets the clock)
    MAP_HOME = 8,     // x, y (i32, 1/16 units) of the home of the driver; empty: none
    MAP_ROUTE = 9,    // the route near the car: x, y (i32, units) of a point, then zigzag varint steps x, y to the next ones; empty: none
    MAP_COLORS = 10,  // MAP_COLORS_COUNT colors (red, green, blue) in the order of map_colors_t, then 1 if the map is light, else 0
    MAP_DATE = 11,    // year after 2000, month, day (main.c sets the clock)
    MAP_LIMIT = 12,   // speed limit of the road (u8, km/h); 0: not known
    MAP_LANES = 13,   // before a turn, one byte for each lane from the left: its arrows (lane_t); empty: none
    MAP_NOTE = 14,    // note_t (u8), then title and detail, each ended by a 0 (main.c shows it)
    MAP_ZOOM = 15,    // millimeters per pixel (u16), so that the gauge shows as much ground as the phone; 0: by the speed
    MAP_UNITS = 16,   // 1: mph, °F and psi, 0: km/h, °C and kPa, on all faces (main.c)
    MAP_DEMO = 17,    // 1: start the demo (demo.h), 0: end it (main.c)
    MAP_CAR = 18,     // what shows the car: map_car_t (u8)
    MAP_PAIR = 19,    // the first message of a phone: see pairing_message(). The result of the write is a pair_answer_t (phone_link.c)
    MAP_UNPAIR = 20,  // empty: the gauge forgets this phone (phone_link.c)
} map_message_t;

#define MAP_LANES_MOST 8
typedef enum { LANE_LEFT = 1, LANE_HALF_LEFT = 2, LANE_AHEAD = 4, LANE_HALF_RIGHT = 8, LANE_RIGHT = 16, LANE_BACK = 32, LANE_GOOD = 128 } lane_t; // GOOD: for the route
typedef struct {
    int limit;        // km/h; 0: not known
    int lane_count;
    uint8_t lanes[MAP_LANES_MOST];
    bool position;    // known, now or from the last drive
    float speed;      // km/h, from the phone's GPS; NAN without the phone
    int turn_meters;  // -1: no route
    char distance[24], street[64], arrival[48], road[64];
    char exit[16];    // the number of the exit that the next turn is; "-": an exit without a number; empty: no exit
    uint8_t arrow[MAP_ICON * MAP_ICON]; // 0 to 255
    unsigned arrow_version;
} map_info_t;

typedef enum { MAP_NOTHING, MAP_SAME, MAP_NEW } map_frame_t;
void map_reserve(void); // the memory for the pictures, once at the start: later a swipe may have taken it
// The themes of the phone app, in themes.h; then colors from the phone that are none of these
typedef enum { MAP_NIGHT, MAP_VICE, MAP_DAY, MAP_PHONE = 19, MAP_STYLES } map_style_t;
const char *map_style_name(int style); // as in the app
int map_phone_style(void);             // the one with the colors that the phone sent last, else MAP_PHONE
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
// The car on the map, kept in the same way
typedef enum { CAR_ARROW, CAR_MUSTANG, CARS } map_car_t;
int map_car(void);
void map_set_car(int car);
// The theme of the phone, kept in the same way. The colors: ground, rim of the roads, car, its rim, two that are
// not used, route, then green, water, building, stream, rail, service, minor, tertiary, secondary, primary, ramp, trunk, motorway
#define MAP_COLORS_COUNT 20
typedef struct { uint16_t colors[MAP_COLORS_COUNT]; bool light, set; } map_colors_t;
const map_colors_t *map_colors(void);
void map_set_colors(const map_colors_t *colors);
const map_info_t *map_info(void);
// The nearest tile that is on the SD card and not in memory. Another task reads it (card_read), then map_add() takes it.
bool map_wanted(int *x, int *y);
bool map_add(const uint8_t *data, size_t tile, size_t names);
// Move on by dt seconds. MAP_NOTHING: there is no position yet. MAP_SAME: the last picture is still right,
// for example at a red light. map_paint() draws a part of the picture, at most 64 rows: the columns left to right and the rows
// top to bottom, where pixel 0, 0 of the glass would be at pixels. Two tasks with a raster each may draw two parts at
// the same time. In between, none of the functions that change the map may run.
struct raster;
struct layer;
const struct layer *map_set_signs(const struct layer *signs); // returns those before; over the map; also when there is no position yet
// The columns of some rows that have to go to the glass, at most three parts from even to even. all: also the solid signs. Returns their number
int map_parts(int top, int bottom, bool all, int16_t from[3], int16_t to[3]);
map_frame_t map_begin(float dt);
void map_paint(struct raster *r, uint16_t *pixels, int stride, int left, int right, int top, int bottom);
// Roads and buildings take most of the time. They are drawn rarely, with the north up, on a picture that is wider than
// the glass. map_paint() turns and moves it, and adds the route, the places and the car. Without a wide picture
// that fits, it draws all. When map_wide_wanted() is true, a task of its own calls map_wide_paint()
// with a wide raster until it returns false. The other functions may run at the same time.
bool map_loading(void); // roads near the car are missing in the picture
bool map_turned(void); // the last picture came from the wide one
bool map_wide_wanted(void);
bool map_wide_paint(struct raster *r);
