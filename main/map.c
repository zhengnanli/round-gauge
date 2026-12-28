#include "map.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "blips.h"
#include "card.h"
#include "raster.h"

#define TILES 6
#define TILE_UNITS 4096
#define RGB(h) ((uint16_t)(((h) >> 8 & 0xF800) | ((h) >> 5 & 0x07E0) | ((h) >> 3 & 0x1F)))

// The places have a kind for each marker of blips.h but the home.
enum { GREEN, WATER, BUILDING, STREAM, RAIL, SERVICE, MINOR, TERTIARY, SECONDARY, PRIMARY, LINK, TRUNK, MOTORWAY, PLACES,
       KINDS = PLACES + BLIP_HOME };

static const struct { float meters, least; } widths[PLACES] = { // meters, and pixels at least
    [STREAM] = {5, 2},   [RAIL] = {2, 1.5f}, [SERVICE] = {4, 1.5f}, [MINOR] = {8, 3},  [TERTIARY] = {10, 4},
    [SECONDARY] = {12, 5}, [PRIMARY] = {14, 6}, [LINK] = {7, 4},     [TRUNK] = {16, 7}, [MOTORWAY] = {18, 8}};

// edge: rim of the roads. rim: rim of the car. ring, track: the way to the turn. route: as in the phone app.
static struct { uint16_t ground, edge, car, rim, ring, track, route, kinds[PLACES]; } styles[MAP_STYLES] = {
    [MAP_NIGHT] = {RGB(0x111827), RGB(0x0A0F1A), RGB(0xFFFFFF), RGB(0xFF3FA4), RGB(0xFFB03A), RGB(0x1D2740), RGB(0x4ADE80),
        {[GREEN] = RGB(0x1E4D35), [WATER] = RGB(0x1B6FA8), [BUILDING] = RGB(0x1E293D), [STREAM] = RGB(0x1B6FA8),
         [RAIL] = RGB(0x3B4152), [SERVICE] = RGB(0x2E3A52), [MINOR] = RGB(0x46566F), [TERTIARY] = RGB(0x5D7090),
         [SECONDARY] = RGB(0x7286A8), [PRIMARY] = RGB(0x92A4C4), [LINK] = RGB(0xB98A4A), [TRUNK] = RGB(0xD39B4A),
         [MOTORWAY] = RGB(0xF0A840)}},
    [MAP_VICE] = {RGB(0x1D0B3A), RGB(0x12052A), RGB(0xFFF4C8), RGB(0xFF7A3D), RGB(0xFF6AC8), RGB(0x3A1560), RGB(0x40F4FF),
        {[GREEN] = RGB(0x0E5A5C), [WATER] = RGB(0x12A5B8), [BUILDING] = RGB(0x35165E), [STREAM] = RGB(0x12A5B8),
         [RAIL] = RGB(0x5A3A86), [SERVICE] = RGB(0x5B2A86), [MINOR] = RGB(0x9B3FA8), [TERTIARY] = RGB(0xC84AB4),
         [SECONDARY] = RGB(0xF255B0), [PRIMARY] = RGB(0xFF7FB8), [LINK] = RGB(0xF08A4A), [TRUNK] = RGB(0xFFA04F),
         [MOTORWAY] = RGB(0xFFC24F)}},
    [MAP_DAY] = {RGB(0xEDE9E0), RGB(0xBDB7AB), RGB(0x2A6BFF), RGB(0xFFFFFF), RGB(0xFFB03A), RGB(0xB9B3A8), RGB(0x1766FF),
        {[GREEN] = RGB(0xBFE0AE), [WATER] = RGB(0x8CC9F0), [BUILDING] = RGB(0xDDD6C9), [STREAM] = RGB(0x8CC9F0),
         [RAIL] = RGB(0xA9A39A), [SERVICE] = RGB(0xFAF8F4), [MINOR] = RGB(0xFFFFFF), [TERTIARY] = RGB(0xFFFFFF),
         [SECONDARY] = RGB(0xFFF0B8), [PRIMARY] = RGB(0xFFE08A), [LINK] = RGB(0xFFC070), [TRUNK] = RGB(0xFFB65C),
         [MOTORWAY] = RGB(0xFF9A3D)}}};
static volatile int style = MAP_NIGHT;

void map_set_style(int s) { style = s; }

static map_colors_t phone_colors;
static unsigned colors_version;
const map_colors_t *map_colors(void) { return &phone_colors; }
void map_set_colors(const map_colors_t *c)
{
    _Static_assert(sizeof styles[0] == sizeof c->colors, "map_colors_t has the colors of a style");
    phone_colors = *c, colors_version++;
    memcpy(&styles[MAP_PHONE], c->colors, sizeof styles[0]);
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
static unsigned tiles_version;
static map_info_t info = {.turn_meters = -1};
static double car_x, car_y;                 // world units: 4096 to a z14 tile
static double fix_x, fix_y;                 // the last position from the phone, moved on by speed
static float heading, fix_heading, speed;   // radians, m/s
static float sent_heading, turning;         // as the phone sent it, and how fast it changes (radians/s)
static float heading_rate, rate_x, rate_y;  // how fast the picture moves: radians/s, units/s
static float age;                          // seconds since the last position
static float meters_per_unit = 0.5f, zoom = 1.3f; // zoom: meters per pixel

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
    free(tiles[place].features), free(tiles[place].points), free(tiles[place].names);
    tiles[place] = t;
    tiles_version++;
    return true;
}

#define REACH_M 900 // farther than the screen shows

bool map_wanted(int *wx, int *wy)
{
    if (!info.position) return false;
    const double reach = REACH_M / meters_per_unit;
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
        text(data, end, info.arrival, sizeof info.arrival);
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
#define TURN_NEAR 400 // meters: the ring starts to fill

#define BANDS 12 // rows are drawn in bands, by one or two tasks
#define ROWS ((MAP_SIZE + BANDS - 1) / BANDS)
#define MAX_VISIBLE 5000

static struct {
    float turn_x, turn_y;            // cosine and sine of the heading, over units per pixel
    float ox[TILES], oy[TILES];      // from the car to the corner of the tile
    int style;
    float width[PLACES];
    int blip_scale;                  // which bit of a place counts
    point_t home;
    unsigned home_version;
    point_t route[ROUTE_POINTS];
    int route_count;
    float route_width;
    unsigned route_version, colors_version;
    int first[KINDS + 1];            // in visible
    int turn_meters;
    double x, y;                     // of the car
    unsigned tiles_version;
    bool drawn;
} frame;
static struct { uint16_t feature; uint8_t tile; int16_t x0, y0, x1, y1; } *visible; // on the glass, pixels
static atomic_int next_band;

static inline point_t to_screen(float x, float y)
{
    return (point_t){CAR_X + x * frame.turn_x + y * frame.turn_y, CAR_Y - x * frame.turn_y + y * frame.turn_x};
}

static void find_visible(void)
{
    if (!visible) visible = malloc(MAX_VISIBLE * sizeof *visible);
    if (!visible) abort();
    int n = 0;
    const float cx = fabsf(frame.turn_x) / 2, cy = fabsf(frame.turn_y) / 2, middle = MAP_SIZE / 2;
    // The middle of the glass and its reach, in units from the car
    const float square = frame.turn_x * frame.turn_x + frame.turn_y * frame.turn_y, up = CAR_Y - middle;
    const float mx = up * frame.turn_y / square, my = -up * frame.turn_x / square;
    for (int kind = 0; kind < KINDS; kind++) {
        frame.first[kind] = n;
        const float rim = kind <= BUILDING ? 1 : kind >= PLACES ? BLIP_WIDTH / 2 + 1 : frame.width[kind] / 2 + 3;
        for (int i = 0; i < TILES; i++) {
            const tile_t *t = &tiles[i];
            if (!t->features) continue;
            const float reach = (middle + rim) / sqrtf(square), tx = mx - frame.ox[i], ty = my - frame.oy[i];
            const int x0 = tx - reach - 1, x1 = tx + reach + 1, y0 = ty - reach - 1, y1 = ty + reach + 1;
            for (int k = t->first[kind]; k < t->first[kind + 1] && n < MAX_VISIBLE; k++) {
                const feature_t *f = &t->features[k];
                if (kind >= PLACES && !(f->count >> frame.blip_scale & 1)) continue;
                if (f->x0 > x1 || f->x1 < x0 || f->y0 > y1 || f->y1 < y0) continue;
                const point_t p = to_screen((f->x0 + f->x1) * 0.5f + frame.ox[i], (f->y0 + f->y1) * 0.5f + frame.oy[i]);
                const float w = f->x1 - f->x0, h = f->y1 - f->y0;
                const float rx = w * cx + h * cy + rim, ry = w * cy + h * cx + rim;
                // From the middle of the glass to the box
                float dx = fabsf(p.x - middle) - rx, dy = fabsf(p.y - middle) - ry;
                if (dx < 0) dx = 0;
                if (dy < 0) dy = 0;
                if (dx * dx + dy * dy > middle * middle) continue;
                visible[n].feature = k, visible[n].tile = i;
                visible[n].x0 = fmaxf(p.x - rx, -1), visible[n].x1 = fminf(p.x + rx + 1, MAP_SIZE);
                visible[n].y0 = fmaxf(p.y - ry, -1), visible[n].y1 = fminf(p.y + ry + 1, MAP_SIZE);
                n++;
            }
        }
    }
    frame.first[KINDS] = n;
}

typedef struct { raster_t *raster; int top, bottom, left, right; } band_t;

static void draw_area(const band_t *b, int tile, const feature_t *f, uint16_t color)
{
    const int16_t *p = tiles[tile].points + f->point;
    for (int ring = 0; ring < f->count; ring++) {
        const int count = *p++;
        for (int i = 0; i < count; i++, p += 2)
            raster_area_point(b->raster, to_screen(p[0] + frame.ox[tile], p[1] + frame.oy[tile]), i == 0);
    }
    raster_area_fill(b->raster, color);
}

static void draw_line(const band_t *b, int tile, const feature_t *f, float width, uint16_t color)
{
    const int16_t *p = tiles[tile].points + f->point;
    point_t last = to_screen(p[0] + frame.ox[tile], p[1] + frame.oy[tile]);
    for (int i = 1; i < f->count; i++) {
        const point_t now = to_screen(p[2 * i] + frame.ox[tile], p[2 * i + 1] + frame.oy[tile]);
        const float dx = now.x - last.x, dy = now.y - last.y;
        if (dx * dx + dy * dy < 1 && i + 1 < f->count) continue; // too short to see
        raster_line(b->raster, last, now, width, color);
        last = now;
    }
}

static void draw_kinds(const band_t *b, int from, int to, float extra, const uint16_t *colors, uint16_t edge)
{
    for (int kind = from; kind <= to; kind++)
        for (int k = frame.first[kind]; k < frame.first[kind + 1]; k++) {
            if (visible[k].y0 >= b->bottom || visible[k].y1 < b->top || visible[k].x0 >= b->right || visible[k].x1 < b->left) continue;
            const feature_t *f = &tiles[visible[k].tile].features[visible[k].feature];
            if (kind <= BUILDING) draw_area(b, visible[k].tile, f, colors[kind]);
            else draw_line(b, visible[k].tile, f, frame.width[kind] + extra, extra > 0 ? edge : colors[kind]);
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
    for (int kind = PLACES; kind < KINDS; kind++)
        for (int k = frame.first[kind]; k < frame.first[kind + 1]; k++) {
            const int tile = visible[k].tile;
            const feature_t *f = &tiles[tile].features[visible[k].feature];
            draw_blip(b, to_screen(f->x0 + frame.ox[tile], f->y0 + frame.oy[tile]), kind - PLACES, edge);
        }
    if (home.set) draw_blip(b, frame.home, BLIP_HOME, edge);
}

// The home stays at the rim while it is farther away, clear of the speed and the name of the road (face_map.c).
static point_t home_on_screen(void)
{
    const float middle = MAP_SIZE / 2, reach = 210;
    point_t p = to_screen(home.x - car_x, home.y - car_y);
    const float dx = p.x - middle, dy = p.y - middle, d = hypotf(dx, dy);
    if (d <= reach) return p;
    p = (point_t){middle + dx * reach / d, middle + dy * reach / d};
    if (p.y < 100 && fabsf(p.x - middle) < 76) p.y = 100;
    if (p.y > 366 && fabsf(p.x - middle) < 128) p.y = 366;
    return p;
}

static void place_route(void)
{
    const float x = route.x - car_x, y = route.y - car_y;
    int n = 0;
    for (int i = 0; i < route.count; i++) {
        const point_t p = to_screen(x + route.points[i].x, y + route.points[i].y);
        if (n && i + 1 < route.count && hypotf(p.x - frame.route[n - 1].x, p.y - frame.route[n - 1].y) < 1) continue; // too short to see
        frame.route[n++] = p;
    }
    frame.route_count = n;
    frame.route_width = fmaxf(ROUTE_METERS / zoom, 7);
}

static void draw_route(const band_t *b, float width, uint16_t color)
{
    const float reach = width / 2 + 1;
    for (int i = 1; i < frame.route_count; i++) {
        const point_t p = frame.route[i - 1], q = frame.route[i];
        if (fminf(p.y, q.y) - reach > b->bottom || fmaxf(p.y, q.y) + reach < b->top || fminf(p.x, q.x) - reach > b->right || fmaxf(p.x, q.x) + reach < b->left) continue;
        raster_line(b->raster, p, q, width, color);
    }
}

static void draw_car(raster_t *r, int s)
{
    static const point_t shape[] = {{0, -25}, {18, 19}, {0, 9}, {-18, 19}};
    for (int pass = 0; pass < 2; pass++) {
        const uint16_t color = pass ? styles[s].car : styles[s].rim;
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
    const float wanted = isnan(info.speed) ? 1.1f : fminf(fmaxf(1.1f + (info.speed - 40) * 0.0186f, 1.1f), 2.4f);
    zoom += (wanted - zoom) * (1 - expf(-dt / 1.5f));

    const float scale = meters_per_unit / zoom;
    const float turned_x = cosf(heading) * scale, turned_y = sinf(heading) * scale;
    const int near = info.turn_meters < TURN_NEAR ? info.turn_meters : TURN_NEAR, now = style; // the user interface may change it
    // How far a point at the rim has moved since the last picture
    const float slack = 0.1f / meters_per_unit * zoom, far = MAP_SIZE / scale;
    if (frame.drawn && frame.style == now && frame.turn_meters == near && frame.tiles_version == tiles_version && frame.home_version == home_version && frame.route_version == route.version && frame.colors_version == colors_version
        && fabs(car_x - frame.x) + fabs(car_y - frame.y) < slack
        && (fabsf(turned_x - frame.turn_x) + fabsf(turned_y - frame.turn_y)) * far < 0.1f) return MAP_SAME;
    frame.drawn = true, frame.style = now, frame.turn_meters = near, frame.tiles_version = tiles_version, frame.home_version = home_version, frame.route_version = route.version, frame.colors_version = colors_version;
    frame.x = car_x, frame.y = car_y, frame.turn_x = turned_x, frame.turn_y = turned_y;
    for (int k = STREAM; k < PLACES; k++) frame.width[k] = fmaxf(widths[k].meters / zoom, widths[k].least);
    for (int i = 0; i < TILES; i++)
        frame.ox[i] = (double)tiles[i].x * TILE_UNITS - car_x, frame.oy[i] = (double)tiles[i].y * TILE_UNITS - car_y;
    for (frame.blip_scale = 0; frame.blip_scale < BLIP_SCALES - 1 && blip_scales[frame.blip_scale] < zoom - 0.05f;) frame.blip_scale++;
    if (home.set) frame.home = home_on_screen();
    place_route();
    find_visible();
    atomic_store(&next_band, 0);
    return MAP_NEW;
}

void map_paint(raster_t *r, uint16_t *pixels)
{
    const int s = frame.style;
    const uint16_t *colors = styles[s].kinds, edge = styles[s].edge;
    for (int i; (i = atomic_fetch_add(&next_band, 1)) < BANDS;) {
        band_t b = {r, i * ROWS, (i + 1) * ROWS < MAP_SIZE ? (i + 1) * ROWS : MAP_SIZE, 0, 0};
        raster_reach(b.top, b.bottom, &b.left, &b.right);
        raster_begin(r, pixels, b.top, b.bottom, styles[s].ground);
        draw_kinds(&b, GREEN, RAIL, 0, colors, edge);
        draw_kinds(&b, MINOR, PRIMARY, 3, colors, edge);
        draw_kinds(&b, SERVICE, PRIMARY, 0, colors, edge);
        draw_kinds(&b, LINK, MOTORWAY, 3, colors, edge);
        draw_kinds(&b, LINK, MOTORWAY, 0, colors, edge);
        draw_route(&b, frame.route_width + 4, edge);
        draw_route(&b, frame.route_width, styles[s].route);
        draw_places(&b, styles[MAP_VICE].edge);
        draw_car(r, s);
        if (frame.turn_meters >= 0) raster_ring(r, 230, 220, 1 - frame.turn_meters / (float)TURN_NEAR, styles[s].ring, styles[s].track);
    }
}
