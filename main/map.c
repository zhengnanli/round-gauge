#include "map.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "blips.h"
#include "mustang.h"
#include "card.h"
#include "raster.h"
#include <sys/param.h>
#include "fetch.h"

#define TILES 6
#define TILE_UNITS 4096
#define RGB(h) ((uint16_t)(((h) >> 8 & 0xF800) | ((h) >> 5 & 0x07E0) | ((h) >> 3 & 0x1F)))

// The places have a kind for each marker of blips.h but the home.
enum { GREEN, WATER, BUILDING, STREAM, RAIL, SERVICE, MINOR, TERTIARY, SECONDARY, PRIMARY, LINK, TRUNK, MOTORWAY, PLACES,
       KINDS = PLACES + BLIP_HOME };

static const struct { float meters, least; } widths[PLACES] = { // meters, and pixels at least
    [STREAM] = {5, 2},   [RAIL] = {2, 1.5f}, [SERVICE] = {4, 1.5f}, [MINOR] = {8, 3},  [TERTIARY] = {10, 4},
    [SECONDARY] = {12, 5}, [PRIMARY] = {14, 6}, [LINK] = {7, 4},     [TRUNK] = {16, 7}, [MOTORWAY] = {18, 8}};

// The themes of the phone app. edge: rim of the roads. rim: rim of the car. unused: a place in the message MAP_COLORS.
typedef struct { uint16_t ground, edge, car, rim, unused[2], route, kinds[PLACES]; } style_t;
typedef struct { const char *name; uint16_t colors[MAP_COLORS_COUNT]; } theme_t;
static const theme_t themes[] = {
#include "themes.h"
};
_Static_assert(sizeof themes / sizeof *themes == MAP_PHONE, "map_style_t counts the themes");
_Static_assert(sizeof(style_t) == sizeof themes->colors, "a theme has the colors of a style");
static style_t phone_style; // colors that are none of the themes
static const style_t *style_of(int s) { return s == MAP_PHONE ? &phone_style : (const style_t *)themes[s].colors; }
const char *map_style_name(int s) { return s >= 0 && s < MAP_PHONE ? themes[s].name : ""; }
static volatile int style = MAP_NIGHT;

void map_set_style(int s) { style = s; }

static map_colors_t phone_colors;
static unsigned colors_version;
const map_colors_t *map_colors(void) { return &phone_colors; }
void map_set_colors(const map_colors_t *c)
{
    phone_colors = *c, colors_version++;
    memcpy(&phone_style, c->colors, sizeof phone_style);
}

int map_phone_style(void)
{
    for (int i = 0; i < MAP_PHONE; i++) if (!memcmp(themes[i].colors, phone_colors.colors, sizeof phone_colors.colors)) return i;
    return MAP_PHONE;
}

#define PIECE 12 // points in a piece of a line

// Markers that would overlap: the more important one stays. This is settled for a few scales when a tile arrives,
// so that the markers do not flicker while the map turns.
#define BLIP_WIDTH 28   // pixels
#define BLIP_GAP 34     // pixels between the middles of two markers
static const float blip_scales[] = {1.1f, 1.5f, 2.0f, 2.5f}; // meters per pixel
#define BLIP_SCALES (int)(sizeof blip_scales / sizeof *blip_scales)

// The tiles join all roads of a kind, and many buildings, into one shape. They are cut into pieces here, because
// only the pieces on the glass are drawn. A line piece has count points. An area has count rings,
// and the points of each follow its number of points. The count of a place has a bit for each scale that shows it.
typedef struct { int16_t x0, y0, x1, y1; uint32_t point; uint16_t count; } feature_t;
typedef struct {
    int x, y;                // -1: free
    feature_t *features;
    int16_t *points;         // x, y ...
    int count;
    int first[KINDS + 1];    // features of a kind are together
    uint8_t *names;          // from the SD card, else NULL
    size_t names_size;
} tile_t;

static tile_t tiles[TILES];
typedef struct trash { struct trash *next; tile_t tile; } trash_t;
static trash_t *trash; // the wide picture may still need them
static unsigned tiles_version, near_version; // near: with the last tile that the glass shows
static map_info_t info = {.turn_meters = -1};
static double car_x, car_y;                 // world units: 4096 to a z14 tile
static double fix_x, fix_y;                 // the last position from the phone, moved on by speed
static float heading, fix_heading, speed;   // radians, m/s
static float sent_heading, turning;         // as the phone sent it, and how fast it changes (radians/s)
static float heading_rate, rate_x, rate_y;  // how fast the picture moves: radians/s, units/s
static float age;                          // seconds since the last position
static float meters_per_unit = 0.5f, zoom = 1.3f; // zoom: meters per pixel
static float phone_zoom;                   // meters per pixel, see MAP_ZOOM; 0: none

const map_info_t *map_info(void) { return &info; }

static map_place_t last;
static bool have_last;

bool map_last(map_place_t *place)
{
    *place = last;
    return have_last;
}

void map_set_last(const map_place_t *place) { last = *place, have_last = true; }

static map_home_t home;
static unsigned home_version;

map_home_t map_home(void) { return home; }
void map_set_home(map_home_t h) { home = h, home_version++; }

static int car;
int map_car(void) { return car; }
void map_set_car(int c) { if (c >= 0 && c < CARS) car = c; }

// The piece of the route that the phone sent last, in units from its first point
#define ROUTE_POINTS 512
#define ROUTE_METERS 11 // width
static struct { int32_t x, y; struct { int32_t x, y; } points[ROUTE_POINTS]; int count; unsigned version; } route;

void map_reset(void)
{
    route.count = 0, route.version++;
    unsigned version = info.arrow_version + 1;
    info = (map_info_t){.turn_meters = -1, .arrow_version = version, .speed = NAN, .position = have_last};
    speed = turning = heading_rate = rate_x = rate_y = 0;
    if (!have_last) return;
    car_x = fix_x = last.x, car_y = fix_y = last.y, heading = fix_heading = sent_heading = last.heading;
    meters_per_unit = last.meters_per_unit;
    strcpy(info.road, "Last location");
}

typedef struct { const uint8_t *at, *end; bool bad; } reader_t;

static uint32_t varint(reader_t *r)
{
    uint32_t v = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (r->at == r->end) break;
        uint8_t c = *r->at++;
        v |= (uint32_t)(c & 127) << (shift < 32 ? shift : 31);
        if (c < 128) return v;
    }
    r->bad = true;
    return 0;
}

static int step(reader_t *r) { uint32_t v = varint(r); return (int)(v >> 1) ^ -(int)(v & 1); }

typedef struct { tile_t *tile; size_t features, numbers; feature_t now; } builder_t;

static void put(builder_t *b, int v)
{
    if (b->tile->points) b->tile->points[b->numbers] = v;
    b->numbers++;
}

static void open_feature(builder_t *b) { b->now = (feature_t){INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN, b->numbers, 0}; }

static void close_feature(builder_t *b)
{
    if (b->now.count == 0) return;
    if (b->tile->features) b->tile->features[b->features] = b->now;
    b->features++;
    b->now.count = 0;
}

static void put_point(builder_t *b, int x, int y)
{
    put(b, x), put(b, y);
    if (x < b->now.x0) b->now.x0 = x;
    if (x > b->now.x1) b->now.x1 = x;
    if (y < b->now.y0) b->now.y0 = y;
    if (y > b->now.y1) b->now.y1 = y;
}

static bool read_point(reader_t *r, int *x, int *y)
{
    *x += step(r), *y += step(r);
    return !r->bad && *x >= INT16_MIN && *x <= INT16_MAX && *y >= INT16_MIN && *y <= INT16_MAX;
}

static bool read_line(reader_t *r, builder_t *b, uint32_t count, int *x, int *y)
{
    open_feature(b);
    for (uint32_t i = 0; i < count; i++) {
        if (!read_point(r, x, y)) return false;
        put_point(b, *x, *y);
        if (++b->now.count == PIECE && i + 1 < count) { // the next piece begins where this one ends
            close_feature(b);
            open_feature(b);
            put_point(b, *x, *y);
            b->now.count = 1;
        }
    }
    close_feature(b);
    return true;
}

// Holes turn the other way than the outline that they follow.
static bool read_ring(reader_t *r, builder_t *b, uint32_t count, int *x, int *y, int *outline)
{
    const reader_t start = *r;
    int64_t area = 0;
    int fx = *x, fy = *y, lx = 0, ly = 0, firstx = 0, firsty = 0;
    for (uint32_t i = 0; i < count; i++, lx = fx, ly = fy) {
        if (!read_point(r, &fx, &fy)) return false;
        if (i == 0) firstx = fx, firsty = fy;
        else area += (int64_t)lx * fy - (int64_t)fx * ly;
    }
    area += (int64_t)lx * firsty - (int64_t)firstx * ly;
    const int turn = area < 0 ? -1 : 1;
    if (*outline == 0) *outline = turn;
    if (turn == *outline || b->now.count == UINT16_MAX) {
        close_feature(b);
        open_feature(b);
    }
    *r = start;
    put(b, count);
    while (count--) {
        read_point(r, x, y);
        put_point(b, *x, *y);
    }
    b->now.count++;
    return true;
}

// Reads all features. The first call has no memory and only counts.
static bool read_features(reader_t r, tile_t *t, size_t *features, size_t *numbers)
{
    builder_t b = {.tile = t};
    int last = 0;
    while (r.at < r.end) {
        const int kind = *r.at++;
        uint32_t parts = varint(&r);
        if (kind >= KINDS || kind < last || parts == 0 || parts > UINT16_MAX) return false;
        if (t->features) for (int k = last + 1; k <= kind; k++) t->first[k] = b.features;
        last = kind;
        int x = 0, y = 0, outline = 0;
        while (parts--) {
            const uint32_t count = varint(&r);
            if (r.bad || count == 0 || count > INT16_MAX || count > (size_t)(r.end - r.at)) return false;
            if (!(kind <= BUILDING ? read_ring(&r, &b, count, &x, &y, &outline) : read_line(&r, &b, count, &x, &y))) return false;
        }
        close_feature(&b);
    }
    if (t->features) for (int k = last + 1; k <= KINDS; k++) t->first[k] = b.features;
    *features = b.features, *numbers = b.numbers;
    return !r.bad;
}

static void settle_blips(tile_t *t)
{
    const int first = t->first[PLACES], end = t->count;
    feature_t *f = t->features;
    for (int i = first; i < end; i++) f[i].count = 0;
    for (int s = 0; s < BLIP_SCALES; s++) {
        const float gap = BLIP_GAP * blip_scales[s] / meters_per_unit, gap2 = gap * gap;
        for (int i = end - 1; i >= first; i--) {
            bool free = true;
            for (int k = end - 1; free && k > i; k--) {
                const float dx = f[k].x0 - f[i].x0, dy = f[k].y0 - f[i].y0;
                free = !(f[k].count >> s & 1) || dx * dx + dy * dy >= gap2;
            }
            if (free) f[i].count |= 1 << s;
        }
    }
}

static int32_t i32(const uint8_t *p) { return (int32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24); }

static bool read_route(const uint8_t *data, size_t size)
{
    route.count = 0, route.version++;
    if (size == 0) return true;
    if (size < 10) return false;
    route.x = i32(data), route.y = i32(data + 4);
    reader_t r = {data + 8, data + size, false};
    int x = 0, y = 0, count = 1;
    route.points[0].x = route.points[0].y = 0;
    while (r.at < r.end) {
        const int dx = step(&r), dy = step(&r), most = 1 << 20;
        if (r.bad || count == ROUTE_POINTS || dx > most || dx < -most || dy > most || dy < -most) return false;
        route.points[count].x = x += dx, route.points[count++].y = y += dy;
    }
    route.count = count;
    return true;
}

static double tile_distance(const tile_t *t)
{
    return t->features ? hypot((t->x + 0.5) * TILE_UNITS - fix_x, (t->y + 0.5) * TILE_UNITS - fix_y) : INFINITY;
}

#define NEAR_M 350 // about what the glass shows
static bool near_tile(const tile_t *t)
{
    const double reach = NEAR_M / meters_per_unit, x = fix_x / TILE_UNITS - t->x, y = fix_y / TILE_UNITS - t->y, r = reach / TILE_UNITS;
    return x > -r && x < 1 + r && y > -r && y < 1 + r;
}

static bool add_tile(const uint8_t *data, size_t size, const uint8_t *names, size_t names_size)
{
    if (size < 4) return false;
    tile_t t = {.x = data[0] | data[1] << 8, .y = data[2] | data[3] << 8};
    const reader_t r = {data + 4, data + size, false};
    size_t features, numbers;
    if (!read_features(r, &t, &features, &numbers)) return false;
    t.features = malloc((features + 1) * sizeof *t.features);
    t.points = malloc((numbers + 1) * sizeof *t.points);
    if (names) t.names = malloc(names_size + 1), t.names_size = names_size;
    if (features > UINT16_MAX || !t.features || !t.points || (names && !t.names)) {
        free(t.features), free(t.points), free(t.names);
        return false;
    }
    if (names) memcpy(t.names, names, names_size);
    read_features(r, &t, &features, &numbers);
    t.count = features;
    settle_blips(&t);
    // Take the place of the same tile, or of a free one, or of the farthest.
    int place = 0;
    for (int i = 0; i < TILES; i++) {
        if (tiles[i].features && tiles[i].x == t.x && tiles[i].y == t.y) {
            place = i;
            break;
        }
        if (tile_distance(&tiles[i]) > tile_distance(&tiles[place])) place = i;
    }
    if (tiles[place].features) {
        trash_t *old = malloc(sizeof *old);
        if (!old) abort();
        *old = (trash_t){trash, tiles[place]};
        trash = old;
    }
    tiles[place] = t;
    tiles_version++;
    if (near_tile(&t)) near_version = tiles_version;
    return true;
}

#define REACH_M 900 // farther than the screen shows

static bool wanted(double meters, int *wx, int *wy)
{
    if (!info.position) return false;
    const double reach = meters / meters_per_unit;
    double nearest = INFINITY;
    for (int x = (fix_x - reach) / TILE_UNITS; x <= (int)((fix_x + reach) / TILE_UNITS); x++)
        for (int y = (fix_y - reach) / TILE_UNITS; y <= (int)((fix_y + reach) / TILE_UNITS); y++) {
            bool have = !card_has(x, y);
            for (int i = 0; i < TILES; i++) have |= tiles[i].features && tiles[i].x == x && tiles[i].y == y;
            double d = hypot((x + 0.5) * TILE_UNITS - fix_x, (y + 0.5) * TILE_UNITS - fix_y);
            if (!have && d < nearest) nearest = d, *wx = x, *wy = y;
        }
    return nearest < INFINITY;
}

bool map_wanted(int *x, int *y) { return wanted(REACH_M, x, y); }

bool map_add(const uint8_t *data, size_t tile, size_t names) { return add_tile(data, tile, data + tile, names); }

static float to_segment(float x, float y, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    float t = l == 0 ? 0 : fminf(fmaxf(((x - ax) * dx + (y - ay) * dy) / l, 0), 1);
    return hypotf(x - ax - t * dx, y - ay - t * dy);
}

#define ROAD_NEAR 18  // meters: farther from all roads, the car is on a parking lot or a new road
#define ROAD_TURNED 14 // meters that a road across the way of the car counts as farther

// From the position to the road that the car is on, in units; 0, 0 without one.
static point_t to_road(void)
{
    const float east = sinf(fix_heading), south = -cosf(fix_heading), near = ROAD_NEAR / meters_per_unit, turned = ROAD_TURNED / meters_per_unit;
    float best = near + turned;
    point_t found = {0, 0};
    for (int i = 0; i < TILES; i++) {
        const tile_t *t = &tiles[i];
        if (!t->features) continue;
        const double wx = fix_x - (double)t->x * TILE_UNITS, wy = fix_y - (double)t->y * TILE_UNITS;
        if (wx < -near || wy < -near || wx > TILE_UNITS + near || wy > TILE_UNITS + near) continue;
        const float x = wx, y = wy;
        for (int k = t->first[SERVICE]; k < t->first[PLACES]; k++) {
            const feature_t *f = &t->features[k];
            if (x < f->x0 - near || x > f->x1 + near || y < f->y0 - near || y > f->y1 + near) continue;
            const int16_t *p = t->points + f->point;
            for (int n = 1; n < f->count; n++, p += 2) {
                const float dx = p[2] - p[0], dy = p[3] - p[1], l = dx * dx + dy * dy;
                if (l == 0) continue;
                const float along = fminf(fmaxf(((x - p[0]) * dx + (y - p[1]) * dy) / l, 0), 1);
                const point_t to = {p[0] + along * dx - x, p[1] + along * dy - y};
                const float far = hypotf(to.x, to.y), cost = far + turned * fabsf(east * dy - south * dx) / sqrtf(l);
                if (far < near && cost < best) best = cost, found = to;
            }
        }
    }
    return found;
}

// The nearest named road within 25 m, if the tile under the car came from the card.
static void find_road(void)
{
    const int tx = fix_x / TILE_UNITS, ty = fix_y / TILE_UNITS;
    const tile_t *t = NULL;
    for (int i = 0; i < TILES; i++)
        if (tiles[i].features && tiles[i].names && tiles[i].x == tx && tiles[i].y == ty) t = &tiles[i];
    if (!t) return;
    const float px = fix_x - (double)tx * TILE_UNITS, py = fix_y - (double)ty * TILE_UNITS;
    float best = 25 / meters_per_unit;
    const uint8_t *found = NULL;
    reader_t r = {t->names, t->names + t->names_size, false};
    while (r.at < r.end && !r.bad) {
        const uint8_t *name = r.at;
        if (*name >= r.end - r.at) break;
        r.at += 1 + *name;
        int x = 0, y = 0;
        for (uint32_t parts = varint(&r); parts > 0 && !r.bad; parts--) {
            int lx = 0, ly = 0;
            uint32_t count = varint(&r);
            for (uint32_t i = 0; i < count && !r.bad; i++, lx = x, ly = y) {
                x += step(&r), y += step(&r);
                float d = i ? to_segment(px, py, lx, ly, x, y) : INFINITY;
                if (d < best) best = d, found = name;
            }
        }
    }
    size_t n = found ? *found : 0;
    if (n >= sizeof info.road) n = sizeof info.road - 1;
    if (found) memcpy(info.road, found + 1, n);
    info.road[n] = 0;
}

static int u16(const uint8_t *p) { return p[0] | p[1] << 8; }

static const uint8_t *text(const uint8_t *p, const uint8_t *end, char *out, size_t room)
{
    size_t n = 0;
    for (; p < end && *p; p++)
        if (n + 1 < room) out[n++] = *p;
    out[n] = 0;
    return p < end ? p + 1 : end;
}

#define MOST_TURNING 1.0f // radians/s
// Between two positions the map turns on, with a part of the last turning speed that fades. More of it, or a stiffer
// spring, follows a corner sooner but less smoothly, and turns too far at its end.
#define TURN_ON 0.5f
#define TURN_FADE 0.8f    // seconds
#define TURN_STIFFNESS 3  // 1/s
#ifndef MOVE_STIFFNESS
#define MOVE_STIFFNESS 4
#endif

bool map_message(uint8_t type, const uint8_t *data, size_t size)
{
    const uint8_t *end = data + size;
    switch (type) {
    case MAP_POSITION: {
        if (size != 14 && size != 15) return false;
        fix_x = i32(data) / 16.0, fix_y = i32(data + 4) / 16.0;
        const float before = sent_heading;
        fix_heading = sent_heading = u16(data + 8) * (float)M_PI / 18000;
        speed = u16(data + 10) / 100.0f;
        turning = age > 0.3f && age < 3 && speed > 1.5f ? TURN_ON * remainderf(sent_heading - before, 2 * (float)M_PI) / age : 0;
        turning = fminf(fmaxf(turning, -MOST_TURNING), MOST_TURNING);
        info.speed = speed * 3.6f;
        if (size == 15) speed *= data[14]; // on the map only: the number stays the speed of the drive
        if (u16(data + 12)) meters_per_unit = u16(data + 12) / 10000.0f;
        if (!info.position || hypot(fix_x - car_x, fix_y - car_y) * meters_per_unit > 150) // first, or a jump
            car_x = fix_x, car_y = fix_y, heading = fix_heading, turning = heading_rate = rate_x = rate_y = 0;
        info.position = true;
        age = 0;
        if (size == 14) last = (map_place_t){fix_x, fix_y, fix_heading, meters_per_unit}, have_last = true;
        find_road();
        return true;
    }
    case MAP_TILE:
        return add_tile(data, size, NULL, 0);
    case MAP_TURN:
        if (size < 2) {
            info.turn_meters = -1;
            return size == 0;
        }
        info.turn_meters = u16(data);
        data = text(data + 2, end, info.distance, sizeof info.distance);
        data = text(data, end, info.street, sizeof info.street);
        data = text(data, end, info.arrival, sizeof info.arrival);
        text(data, end, info.exit, sizeof info.exit);
        return true;
    case MAP_ARROW:
        if (size != sizeof info.arrow / 2) return false;
        for (size_t i = 0; i < size; i++) info.arrow[2 * i] = (data[i] & 15) * 17, info.arrow[2 * i + 1] = (data[i] >> 4) * 17;
        info.arrow_version++;
        return true;
    case MAP_HOME:
        if (size != 0 && size != 8) return false;
        map_set_home(size ? (map_home_t){i32(data) / 16.0, i32(data + 4) / 16.0, true} : (map_home_t){0});
        return true;
    case MAP_COLORS: {
        if (size != MAP_COLORS_COUNT * 3 + 1) return false;
        map_colors_t c = {.light = data[size - 1], .set = true};
        for (int i = 0; i < MAP_COLORS_COUNT; i++) c.colors[i] = RGB(data[3 * i] << 16 | data[3 * i + 1] << 8 | data[3 * i + 2]);
        if (!phone_colors.set || phone_colors.light != c.light || memcmp(phone_colors.colors, c.colors, sizeof c.colors)) map_set_colors(&c);
        return true;
    }
    case MAP_ROUTE:
        return read_route(data, size);
    case MAP_ZOOM:
        if (size != 2) return false;
        phone_zoom = u16(data) / 1000.0f;
        return true;
    case MAP_CAR:
        if (size != 1 || data[0] >= CARS) return false;
        car = data[0];
        return true;
    case MAP_LIMIT:
        if (size != 1) return false;
        info.limit = data[0];
        return true;
    case MAP_LANES:
        if (size > MAP_LANES_MOST) return false;
        memcpy(info.lanes, data, size);
        info.lane_count = size;
        return true;
    case MAP_ROAD:
        text(data, end, info.road, sizeof info.road);
        return true;
    default:
        return false;
    }
}

// Where the car is on the screen: low, so that more of the road ahead shows.
#define CAR_X (MAP_SIZE / 2)
#define CAR_Y 276

#define MAX_VISIBLE 5000
#define MAX_VISIBLE_WIDE 9000

typedef struct { uint16_t feature; uint8_t tile; int16_t x0, y0, x1, y1; } visible_t; // the box in pixels

typedef struct { point_t from, to; int16_t top, bottom; } piece_t; // of the route

// The map as one picture shows it
typedef struct {
    const tile_t *tiles;
    float turn_x, turn_y;            // cosine and sine of the heading, over units per pixel
    float ox[TILES], oy[TILES];      // from the origin to the corner of the tile
    float at_x, at_y;                // the origin in the picture: the car, or the middle of the wide picture
    int size;
    float reach;                     // from the middle, pixels
    float width[PLACES];
    int first[KINDS + 1];            // in visible
    visible_t *visible;
    int most;
} view_t;

static struct {
    view_t view;
    int style;
    int blip_scale;                  // which bit of a place counts
    bool turned;                     // from the wide picture
    float u, v, along, down;         // see raster_turn()
    point_t home;
    unsigned home_version;
    int car;
    piece_t *route;                  // ROUTE_POINTS
    int route_count;
    float route_width;
    unsigned route_version, colors_version;
    double x, y;                     // of the car
    unsigned tiles_version;
    bool drawn;
} frame;

static inline point_t to_screen(const view_t *v, float x, float y)
{
    return (point_t){v->at_x + x * v->turn_x + y * v->turn_y, v->at_y - x * v->turn_y + y * v->turn_x};
}

// The kinds before "from" are left out.
static void find_visible(view_t *v, int from)
{
    visible_t *const visible = v->visible;
    int n = 0;
    const float cx = fabsf(v->turn_x) / 2, cy = fabsf(v->turn_y) / 2, middle = v->size / 2;
    // The middle of the picture and its reach, in units from the origin
    const float square = v->turn_x * v->turn_x + v->turn_y * v->turn_y, up = v->at_y - middle;
    const float mx = up * v->turn_y / square, my = -up * v->turn_x / square;
    for (int kind = 0; kind < KINDS; kind++) {
        v->first[kind] = n;
        if (kind < from) continue;
        const float rim = kind <= BUILDING ? 1 : kind >= PLACES ? BLIP_WIDTH / 2 + 1 : v->width[kind] / 2 + 3;
        for (int i = 0; i < TILES; i++) {
            const tile_t *t = &v->tiles[i];
            if (!t->features) continue;
            const float reach = (v->reach + rim) / sqrtf(square), tx = mx - v->ox[i], ty = my - v->oy[i];
            const int x0 = tx - reach - 1, x1 = tx + reach + 1, y0 = ty - reach - 1, y1 = ty + reach + 1;
            for (int k = t->first[kind]; k < t->first[kind + 1] && n < v->most; k++) {
                const feature_t *f = &t->features[k];
                if (kind >= PLACES && !(f->count >> frame.blip_scale & 1)) continue;
                if (f->x0 > x1 || f->x1 < x0 || f->y0 > y1 || f->y1 < y0) continue;
                const point_t p = to_screen(v, (f->x0 + f->x1) * 0.5f + v->ox[i], (f->y0 + f->y1) * 0.5f + v->oy[i]);
                const float w = f->x1 - f->x0, h = f->y1 - f->y0;
                const float rx = w * cx + h * cy + rim, ry = w * cy + h * cx + rim;
                // From the middle to the box
                float dx = fabsf(p.x - middle) - rx, dy = fabsf(p.y - middle) - ry;
                if (dx < 0) dx = 0;
                if (dy < 0) dy = 0;
                if (dx * dx + dy * dy > v->reach * v->reach) continue;
                visible[n].feature = k, visible[n].tile = i;
                visible[n].x0 = fmaxf(p.x - rx, -1), visible[n].x1 = fminf(p.x + rx + 1, v->size);
                visible[n].y0 = fmaxf(p.y - ry, -1), visible[n].y1 = fminf(p.y + ry + 1, v->size);
                n++;
            }
        }
    }
    v->first[KINDS] = n;
}

typedef struct { raster_t *raster; const view_t *view; int top, bottom, left, right; } band_t;

static void draw_area(const band_t *b, int tile, const feature_t *f, uint16_t color)
{
    const view_t *v = b->view;
    const int16_t *p = v->tiles[tile].points + f->point;
    for (int ring = 0; ring < f->count; ring++) {
        const int count = *p++;
        for (int i = 0; i < count; i++, p += 2)
            raster_area_point(b->raster, to_screen(v, p[0] + v->ox[tile], p[1] + v->oy[tile]), i == 0);
    }
    raster_area_fill(b->raster, color);
}

static void draw_line(const band_t *b, int tile, const feature_t *f, float width, uint16_t color)
{
    const view_t *v = b->view;
    const int16_t *p = v->tiles[tile].points + f->point;
    point_t last = to_screen(v, p[0] + v->ox[tile], p[1] + v->oy[tile]);
    for (int i = 1; i < f->count; i++) {
        const point_t now = to_screen(v, p[2 * i] + v->ox[tile], p[2 * i + 1] + v->oy[tile]);
        const float dx = now.x - last.x, dy = now.y - last.y;
        if (dx * dx + dy * dy < 1 && i + 1 < f->count) continue; // too short to see
        raster_line(b->raster, last, now, width, color);
        last = now;
    }
}

static void draw_kinds(const band_t *b, int from, int to, float extra, const uint16_t *colors, uint16_t edge)
{
    const view_t *v = b->view;
    const visible_t *visible = v->visible;
    for (int kind = from; kind <= to; kind++)
        for (int k = v->first[kind]; k < v->first[kind + 1]; k++) {
            if (visible[k].y0 >= b->bottom || visible[k].y1 < b->top || visible[k].x0 >= b->right || visible[k].x1 < b->left) continue;
            const feature_t *f = &v->tiles[visible[k].tile].features[visible[k].feature];
            if (kind <= BUILDING) draw_area(b, visible[k].tile, f, colors[kind]);
            else draw_line(b, visible[k].tile, f, v->width[kind] + extra, extra > 0 ? edge : colors[kind]);
        }
}

static void draw_blip(const band_t *b, point_t p, int blip, uint16_t edge)
{
    if (p.y + BLIP_WIDTH / 2 + 1 < b->top || p.y - BLIP_WIDTH / 2 - 1 > b->bottom) return;
    raster_line(b->raster, p, p, BLIP_WIDTH, edge);
    raster_line(b->raster, p, p, BLIP_WIDTH - 4, blip_colors[blip]);
    raster_sign(b->raster, p, blip_signs[blip], BLIP_SIZE, 0xFFFF);
}

static void draw_places(const band_t *b, uint16_t edge)
{
    const view_t *v = b->view;
    const visible_t *visible = v->visible;
    for (int kind = PLACES; kind < KINDS; kind++)
        for (int k = v->first[kind]; k < v->first[kind + 1]; k++) {
            const int tile = visible[k].tile;
            const feature_t *f = &v->tiles[tile].features[visible[k].feature];
            draw_blip(b, to_screen(v, f->x0 + v->ox[tile], f->y0 + v->oy[tile]), kind - PLACES, edge);
        }
    if (home.set) draw_blip(b, frame.home, BLIP_HOME, edge);
}

// The home stays at the rim while it is farther away, clear of the speed and the name of the road (face_map.c).
static point_t home_on_screen(void)
{
    const float middle = MAP_SIZE / 2, reach = 210;
    point_t p = to_screen(&frame.view, home.x - car_x, home.y - car_y);
    const float dx = p.x - middle, dy = p.y - middle, d = hypotf(dx, dy);
    if (d <= reach) return p;
    p = (point_t){middle + dx * reach / d, middle + dy * reach / d};
    if (p.y < 100 && fabsf(p.x - middle) < 76) p.y = 100;
    if (p.y > 366 && fabsf(p.x - middle) < 128) p.y = 366;
    return p;
}

// Only the pieces of the route that the glass shows, each with the rows that it covers
static void place_route(void)
{
    frame.route_width = fmaxf(ROUTE_METERS / zoom, 7);
    const float x = route.x - car_x, y = route.y - car_y, reach = frame.route_width / 2 + 3;
    // It starts at the car: the driven part goes at once. Beside the route, all of it stays
    const float east = sinf(heading), south = -cosf(heading);
    int first = 0;
    float best = 30 / meters_per_unit, along = 0;
    for (int i = 0; i + 1 < route.count; i++) {
        const float ax = x + route.points[i].x, ay = y + route.points[i].y;
        const float dx = route.points[i + 1].x - route.points[i].x, dy = route.points[i + 1].y - route.points[i].y, l = dx * dx + dy * dy;
        if (l == 0) continue;
        const float t = fminf(fmaxf(-(ax * dx + ay * dy) / l, 0), 1), px = ax + t * dx, py = ay + t * dy;
        const float cost = hypotf(px, py) + (dx * east + dy * south < 0 ? 15 / meters_per_unit : 0); // a road may come back beside itself
        if (cost < best) best = cost, first = i, along = t;
    }
    int n = 0;
    point_t last = {0, 0};
    for (int i = first; i < route.count; i++) {
        const point_t p = to_screen(&frame.view, x + route.points[i].x, y + route.points[i].y);
        if (i == first && along > 0) {
            const point_t q = to_screen(&frame.view, x + route.points[i + 1].x, y + route.points[i + 1].y);
            last = (point_t){p.x + along * (q.x - p.x), p.y + along * (q.y - p.y)};
            continue;
        }
        if (i > first) {
            const float dx = p.x - last.x, dy = p.y - last.y;
            if (dx * dx + dy * dy < 1 && i + 1 < route.count) continue; // too short to see
            const float y0 = p.y < last.y ? p.y : last.y, y1 = p.y < last.y ? last.y : p.y;
            const float x0 = p.x < last.x ? p.x : last.x, x1 = p.x < last.x ? last.x : p.x;
            if (y1 > -reach && y0 < MAP_SIZE + reach && x1 > -reach && x0 < MAP_SIZE + reach)
                frame.route[n++] = (piece_t){last, p, fmaxf(y0 - reach, -9), fminf(y1 + reach, MAP_SIZE + 9)};
        }
        last = p;
    }
    frame.route_count = n;
}

static void draw_route(const band_t *b, float width, uint16_t color)
{
    for (const piece_t *p = frame.route; p < frame.route + frame.route_count; p++)
        if (p->top <= b->bottom && p->bottom >= b->top) raster_line(b->raster, p->from, p->to, width, color);
}

static void draw_car(raster_t *r, int s)
{
    if (frame.car == CAR_MUSTANG) {
        raster_picture(r, CAR_X, CAR_Y, mustang_colors, mustang_alpha, MUSTANG_WIDTH, MUSTANG_HEIGHT);
        return;
    }
    static const point_t shape[] = {{0, -25}, {18, 19}, {0, 9}, {-18, 19}};
    for (int pass = 0; pass < 2; pass++) {
        const uint16_t color = pass ? style_of(s)->car : style_of(s)->rim;
        if (!pass) // the rim
            for (int i = 0; i < 4; i++) {
                point_t a = shape[i], b = shape[(i + 1) % 4];
                raster_line(r, (point_t){CAR_X + a.x, CAR_Y + a.y}, (point_t){CAR_X + b.x, CAR_Y + b.y}, 9, color);
            }
        for (int i = 0; i < 4; i++) raster_area_point(r, (point_t){CAR_X + shape[i].x, CAR_Y + shape[i].y}, i == 0);
        raster_area_fill(r, color);
    }
}

// One step of a damped spring: off is the distance to the goal, rate is how fast it changes. The rate never jumps.
static void spring(float *off, float *rate, float stiffness, float dt)
{
    const float fade = expf(-stiffness * dt), pull = (*rate + stiffness * *off) * dt;
    *rate = (*rate - stiffness * pull) * fade;
    *off = (*off + pull) * fade;
}

// Two wide pictures: map_paint() reads one while a task draws the other.
typedef struct {
    uint16_t *pixels, *flat;         // see raster_flat()
    double x, y;                     // its middle, in units
    float scale;                     // pixels per unit
    int style;
    unsigned tiles_version, colors_version;
} wide_t;
static wide_t wide[2];
static view_t *wide_view;            // of the one that is drawn
static tile_t *wide_tiles;
static int wide_front = -1;          // the one to read; -1: none yet
static int wide_band;
enum { WIDE_NONE, WIDE_ASKED, WIDE_DONE };
static atomic_int wide_state;
#define WIDE_BANDS 16                // of 40 rows
#define WIDE_ROWS (MAP_WIDE / WIDE_BANDS)
#define WIDE_AHEAD 1.5f              // seconds that the drawing of the next one may take
#define WIDE_LEAD 40                 // pixels at most that its middle is ahead

// From the car to the middle of the glass, in units, some seconds later
static point_t glass_later(float seconds)
{
    const float along = age < 5 ? speed / meters_per_unit * seconds : 0, turn = fminf(fmaxf(heading_rate * seconds, -0.8f), 0.8f);
    const float up = (CAR_Y - MAP_SIZE / 2) * zoom / meters_per_unit, way = heading + turn / 2;
    return (point_t){along * sinf(way) + up * sinf(heading + turn), -along * cosf(way) - up * cosf(heading + turn)};
}

// Whether the wide picture reaches all of the glass then
static bool covers(const wide_t *w, float seconds)
{
    const point_t m = glass_later(seconds);
    const float x = (car_x - w->x + m.x) * w->scale, y = (car_y - w->y + m.y) * w->scale;
    return fmaxf(fabsf(x), fabsf(y)) + (MAP_SIZE / 2 + 1) * w->scale * zoom / meters_per_unit < MAP_WIDE / 2 - 2;
}

static void choose_wide(void)
{
    if (wide_state == WIDE_DONE) wide_front = wide_front != 0 ? 0 : 1, wide_state = WIDE_NONE;
    if (wide_state == WIDE_NONE)
        while (trash) {
            trash_t *old = trash;
            trash = old->next;
            free(old->tile.features), free(old->tile.points), free(old->tile.names), free(old);
        }
    const float scale = meters_per_unit / zoom;
    const wide_t *w = wide_front < 0 ? NULL : &wide[wide_front];
    const bool same = w && w->style == frame.style && w->colors_version == colors_version;
    frame.turned = same && covers(w, 0);
    if (frame.turned) {
        const float square = scale * scale, a = frame.view.turn_x * w->scale / square, b = frame.view.turn_y * w->scale / square;
        frame.along = a, frame.down = b;
        frame.u = MAP_WIDE / 2 + (car_x - w->x) * w->scale - CAR_X * a + CAR_Y * b;
        frame.v = MAP_WIDE / 2 + (car_y - w->y) * w->scale - CAR_X * b - CAR_Y * a;
    }
    if (wide_state != WIDE_NONE) return;
    if (frame.turned && w->tiles_version == tiles_version && fabsf(w->scale / scale - 1) < 0.06f && covers(w, WIDE_AHEAD)) return;
    wide_t *next = &wide[wide_front != 0 ? 0 : 1];
    const point_t m = glass_later(fminf(3, WIDE_LEAD / fmaxf(speed / zoom, 1)));
    next->x = car_x + m.x, next->y = car_y + m.y;
    next->scale = scale, next->style = frame.style, next->tiles_version = tiles_version, next->colors_version = colors_version;
    memcpy(wide_tiles, tiles, sizeof tiles);
    view_t *v = wide_view;
    v->tiles = wide_tiles, v->turn_x = scale, v->turn_y = 0;
    v->at_x = v->at_y = MAP_WIDE / 2, v->size = MAP_WIDE, v->reach = MAP_WIDE * 0.7072f, v->most = MAX_VISIBLE_WIDE;
    memcpy(v->width, frame.view.width, sizeof v->width);
    for (int i = 0; i < TILES; i++) v->ox[i] = (double)tiles[i].x * TILE_UNITS - next->x, v->oy[i] = (double)tiles[i].y * TILE_UNITS - next->y;
    wide_band = -1;
    wide_state = WIDE_ASKED;
}

bool map_turned(void) { return frame.turned; }

bool map_loading(void)
{
    int x, y;
    return wanted(NEAR_M, &x, &y) || (info.position && (wide_front < 0 || wide[wide_front].tiles_version < near_version));
}
bool map_wide_wanted(void) { return wide_state == WIDE_ASKED; }

static void draw_roads(const band_t *b, int s)
{
    const uint16_t *colors = style_of(s)->kinds, edge = style_of(s)->edge;
    draw_kinds(b, GREEN, RAIL, 0, colors, edge);
    draw_kinds(b, MINOR, PRIMARY, 3, colors, edge);
    draw_kinds(b, SERVICE, PRIMARY, 0, colors, edge);
    draw_kinds(b, LINK, MOTORWAY, 3, colors, edge);
    draw_kinds(b, LINK, MOTORWAY, 0, colors, edge);
}

bool map_wide_paint(raster_t *r)
{
    if (wide_state != WIDE_ASKED) return false;
    const wide_t *w = &wide[wide_front != 0 ? 0 : 1];
    if (wide_band < 0) find_visible(wide_view, 0);
    else {
        const band_t b = {r, wide_view, wide_band * WIDE_ROWS, (wide_band + 1) * WIDE_ROWS, 0, MAP_WIDE};
        raster_begin(r, w->pixels, b.top, b.bottom, style_of(w->style)->ground);
        draw_roads(&b, w->style);
    }
    if (++wide_band < WIDE_BANDS) return true;
    raster_flat(w->pixels, w->flat);
    fetch_ready(w->pixels, MAP_WIDE * MAP_WIDE * sizeof *w->pixels);
    wide_state = WIDE_DONE;
    return false;
}

void map_reserve(void)
{
    wide_view = calloc(1, sizeof *wide_view), wide_tiles = malloc(sizeof tiles);
    frame.route = malloc(ROUTE_POINTS * sizeof *frame.route), frame.view.visible = malloc(MAX_VISIBLE * sizeof(visible_t));
    if (!wide_view || !wide_tiles || !frame.route || !frame.view.visible) abort();
    if (!(wide_view->visible = malloc(MAX_VISIBLE_WIDE * sizeof(visible_t)))) abort();
    for (int i = 0; i < 2; i++) {
        wide[i].pixels = malloc(MAP_WIDE * MAP_WIDE * sizeof *wide[i].pixels), wide[i].flat = malloc(MAP_WIDE / 8 * MAP_WIDE / 8 * sizeof *wide[i].flat);
        if (!wide[i].pixels || !wide[i].flat) abort();
    }
}

map_frame_t map_begin(float dt)
{
    if (!info.position) {
        frame.drawn = false;
        return MAP_NOTHING;
    }
    // The phone knows the position once a second. Between, drive on along the curve, and close the gap smoothly.
    age += dt;
    if (age > 1.5f) turning = 0; // no news: straight on
    fix_heading += turning * dt, turning *= expf(-dt / TURN_FADE);
    const float along = age < 5 ? speed / meters_per_unit : 0, east = along * sinf(fix_heading), south = -along * cosf(fix_heading);
    fix_x += east * dt, fix_y += south * dt;
    float off = remainderf(heading - fix_heading + turning * dt, 2 * (float)M_PI), rate = heading_rate - turning;
    spring(&off, &rate, TURN_STIFFNESS, dt);
    heading = fix_heading + off, heading_rate = rate + turning;
    const point_t road = to_road();
    float off_x = car_x - fix_x + east * dt - road.x, off_y = car_y - fix_y + south * dt - road.y;
    rate_x -= east, rate_y -= south;
    spring(&off_x, &rate_x, MOVE_STIFFNESS, dt), spring(&off_y, &rate_y, MOVE_STIFFNESS, dt);
    car_x = fix_x + road.x + off_x, car_y = fix_y + road.y + off_y, rate_x += east, rate_y += south;
    // 1.1 m per pixel in town, 2.4 on the highway
    const float usual = isnan(info.speed) ? 1.1f : fminf(fmaxf(1.1f + (info.speed - 40) * 0.0186f, 1.1f), 2.4f);
    const float wanted = fminf(fmaxf(phone_zoom > 0 ? phone_zoom : usual, 0.35f), 3.2f); // farther, the tiles in memory do not reach the rim
    zoom += (wanted - zoom) * (1 - expf(-dt / (phone_zoom > 0 ? 0.6f : 1.5f)));

    const float scale = meters_per_unit / zoom;
    const float turned_x = cosf(heading) * scale, turned_y = sinf(heading) * scale;
    const int now = style; // the user interface may change it
    // How far a point at the rim has moved since the last picture
    const float slack = 0.1f / meters_per_unit * zoom, far = MAP_SIZE / scale;
    if (frame.drawn && frame.style == now && wide_state != WIDE_DONE && frame.tiles_version == tiles_version && frame.home_version == home_version && frame.car == car && frame.route_version == route.version && frame.colors_version == colors_version
        && fabs(car_x - frame.x) + fabs(car_y - frame.y) < slack
        && (fabsf(turned_x - frame.view.turn_x) + fabsf(turned_y - frame.view.turn_y)) * far < 0.1f) return MAP_SAME;
    frame.drawn = true, frame.style = now, frame.tiles_version = tiles_version, frame.home_version = home_version, frame.car = car, frame.route_version = route.version, frame.colors_version = colors_version;
    frame.x = car_x, frame.y = car_y;
    view_t *v = &frame.view;
    v->tiles = tiles, v->turn_x = turned_x, v->turn_y = turned_y;
    v->at_x = CAR_X, v->at_y = CAR_Y, v->size = MAP_SIZE, v->reach = MAP_SIZE / 2, v->most = MAX_VISIBLE;
    for (int k = STREAM; k < PLACES; k++) v->width[k] = fmaxf(widths[k].meters / zoom, widths[k].least);
    for (int i = 0; i < TILES; i++)
        v->ox[i] = (double)tiles[i].x * TILE_UNITS - car_x, v->oy[i] = (double)tiles[i].y * TILE_UNITS - car_y;
    for (frame.blip_scale = 0; frame.blip_scale < BLIP_SCALES - 1 && blip_scales[frame.blip_scale] < zoom - 0.05f;) frame.blip_scale++;
    if (home.set) frame.home = home_on_screen();
    place_route();
    choose_wide();
    find_visible(v, frame.turned ? PLACES : 0);
    return MAP_NEW;
}

static const layer_t *signs;
const layer_t *map_set_signs(const layer_t *s)
{
    const layer_t *before = signs;
    signs = s;
    return before;
}

int map_parts(int top, int bottom, bool all, int16_t from[3], int16_t to[3])
{
    int left, right, n = 0;
    raster_reach(top, bottom, &left, &right); // nothing outside the glass: that saves a sixth of the transfer
    left &= ~1, right = (right + 1) & ~1;
    from[0] = left;
    for (int k = 0; k < 2 && signs && !all; k++) {
        int a = 0, b = MAP_SIZE; // solid in all of the rows
        for (int y = top; y < bottom; y++) a = MAX(a, signs->solid[y][k].from), b = MIN(b, signs->solid[y][k].to);
        a = (a + 1) & ~1, b &= ~1;
        if (b - a < 32 || a <= from[n] || b >= right) continue;
        to[n++] = a, from[n] = b;
    }
    to[n] = right;
    return n + 1;
}

void map_paint(raster_t *r, uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    if (!frame.drawn) {
        raster_over(r, pixels, stride, left, right, top, bottom);
        raster_ground(r, 0);
        if (signs) raster_layer(r, signs);
        return;
    }
    const int s = frame.style;
    const uint16_t edge = style_of(s)->edge;
    band_t b = {r, &frame.view, top, bottom, 0, 0};
    raster_reach(top, bottom, &b.left, &b.right);
    if (b.left < left) b.left = left;
    if (b.right > right) b.right = right;
    raster_over(r, pixels, stride, left, right, top, bottom);
    if (frame.turned) raster_turn(r, wide[wide_front].pixels, wide[wide_front].flat, signs, frame.u, frame.v, frame.along, frame.down);
    else {
        raster_ground(r, style_of(s)->ground);
        draw_roads(&b, s);
    }
    draw_route(&b, frame.route_width + 4, edge);
    draw_route(&b, frame.route_width, style_of(s)->route);
    draw_places(&b, style_of(MAP_VICE)->edge);
    draw_car(r, s);
    if (signs) raster_layer(r, signs);
}
