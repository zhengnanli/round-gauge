#include "mvt.h"
#include <stdlib.h>
#include <string.h>
#include "blips.h"

enum { GREEN, WATER, BUILDING, STREAM, RAIL, SERVICE, MINOR, TERTIARY, SECONDARY, PRIMARY, LINK, TRUNK, MOTORWAY, PLACES,
       KINDS = PLACES + BLIP_HOME };

// Lists that grow

typedef struct { void *data; size_t count, room; } list_t;

static void *add(list_t *l, size_t n, size_t each) // NULL: no memory
{
    if (l->count + n > l->room) {
        size_t room = 2 * l->room + n + 64;
        void *more = realloc(l->data, room * each);
        if (!more) return NULL;
        l->data = more, l->room = room;
    }
    void *at = (char *)l->data + l->count * each;
    l->count += n;
    return at;
}

// Protocol buffers

typedef struct { const uint8_t *at, *end; bool bad; } reader_t;

static uint64_t varint(reader_t *r)
{
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (r->at >= r->end) break;
        uint8_t b = *r->at++;
        v |= (uint64_t)(b & 127) << shift;
        if (b < 128) return v;
    }
    r->bad = true;
    return 0;
}

static reader_t sub(reader_t *r)
{
    uint64_t n = varint(r);
    if (r->bad || n > (uint64_t)(r->end - r->at)) {
        r->bad = true;
        return (reader_t){r->end, r->end, true};
    }
    reader_t s = {r->at, r->at + n, false};
    r->at += n;
    return s;
}

static void skip(reader_t *r, uint32_t key)
{
    size_t n = (key & 7) == 1 ? 8 : (key & 7) == 5 ? 4 : 0;
    if ((key & 7) == 0) varint(r);
    else if ((key & 7) == 2) sub(r);
    else if (n && (size_t)(r->end - r->at) >= n) r->at += n;
    else r->bad = true;
}

#define FIELD(number, type) ((number) << 3 | (type))

static bool is(reader_t s, const char *text) { return (size_t)(s.end - s.at) == strlen(text) && memcmp(s.at, text, s.end - s.at) == 0; }

// The state of one conversion

typedef struct { uint32_t at, size; uint8_t kind; } feature_t;
typedef struct { reader_t text; int64_t number; } value_t;
typedef enum { OTHER, CLASS, SUBCLASS, RAMP, BRUNNEL, NAME, REF } tag_t;
struct mvt {
    list_t keys, values;      // tag_t, value_t
    list_t points;            // int16_t x, y of one part
    list_t kept, kept_parts;  // all parts after the simplification; uint32_t: where each part ends, in points
    list_t marks, todo;       // for simplify()
    list_t bytes, features;   // coded features
    list_t names;             // coded
    uint64_t *seen;           // hashes, for joined tiles
    bool failed;             // no memory, or damaged
};
typedef struct mvt work_t;
#define SEEN 16384

static bool is_new(work_t *w, const uint8_t *p, size_t n, int kind)
{
    if (!w->seen) return true;
    uint64_t h = 14695981039346656037ull ^ kind;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    if (h == 0) h = 1;
    for (int tries = 0; tries < 64; tries++) {
        uint64_t *slot = &w->seen[(h + tries) % SEEN];
        if (*slot == h) return false;
        if (*slot == 0) {
            *slot = h;
            return true;
        }
    }
    return true;
}

// Reads a shape part by part: all of them at once can take a megabyte.
typedef struct { reader_t r; uint32_t command; int32_t x, y; } pen_t; // command: the one that begins the next part, or 0

// The next part goes to w->points. False: no more, or w->failed.
static bool next_part(work_t *w, pen_t *pen)
{
    reader_t *r = &pen->r;
    w->points.count = 0;
    while (r->at < r->end && !r->bad) {
        const uint32_t command = pen->command ? pen->command : varint(r);
        pen->command = 0;
        if ((command & 7) == 7) continue; // close
        if ((command & 7) == 1 && w->points.count > 0) {
            pen->command = command;
            return true;
        }
        for (uint32_t n = command >> 3; n > 0 && r->at < r->end; n--) {
            uint32_t a = varint(r), b = varint(r);
            pen->x += (int32_t)(a >> 1 ^ -(a & 1)), pen->y += (int32_t)(b >> 1 ^ -(b & 1));
            int16_t *p = add(&w->points, 1, 2 * sizeof *p);
            if (!p) return !(w->failed = true);
            p[0] = pen->x < -8192 ? -8192 : pen->x > 12288 ? 12288 : pen->x;
            p[1] = pen->y < -8192 ? -8192 : pen->y > 12288 ? 12288 : pen->y;
        }
    }
    if (r->bad) w->failed = true;
    return !r->bad && w->points.count > 0;
}

static int64_t area2(const int16_t *p, size_t n)
{
    int64_t sum = 0;
    for (size_t i = 0, j = n - 1; i < n; j = i++) sum += (int64_t)p[2 * j] * p[2 * i + 1] - (int64_t)p[2 * i] * p[2 * j + 1];
    return sum < 0 ? -sum : sum;
}

static float distance2(const int16_t *p, const int16_t *a, const int16_t *b) // squared, to a line segment
{
    float dx = b[0] - a[0], dy = b[1] - a[1], x = p[0] - a[0], y = p[1] - a[1], l = dx * dx + dy * dy;
    float t = l == 0 ? 0 : (x * dx + y * dy) / l;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    x -= t * dx, y -= t * dy;
    return x * x + y * y;
}

// Douglas and Peucker, without recursion. Adds the points to keep to w->kept.
static bool simplify(work_t *w, const int16_t *p, uint32_t n, float tolerance)
{
    w->marks.count = w->todo.count = 0;
    uint8_t *keep = add(&w->marks, n, 1);
    uint32_t *span = add(&w->todo, 1, 2 * sizeof *span);
    if (!keep || !span) return false;
    memset(keep, n < 3, n);
    keep[0] = keep[n - 1] = 1;
    span[0] = 0, span[1] = n - 1;
    while (w->todo.count > 0) {
        span = (uint32_t *)w->todo.data + 2 * --w->todo.count;
        const uint32_t from = span[0], to = span[1];
        float worst = tolerance * tolerance;
        uint32_t at = 0;
        for (uint32_t i = from + 1; i < to; i++) {
            float d = distance2(p + 2 * i, p + 2 * from, p + 2 * to);
            if (d > worst) worst = d, at = i;
        }
        if (at == 0) continue;
        keep[at] = 1;
        span = add(&w->todo, 2, 2 * sizeof *span);
        if (!span) return false;
        span[0] = from, span[1] = at, span[2] = at, span[3] = to;
    }
    for (uint32_t i = 0; i < n; i++)
        if (keep[i]) {
            int16_t *q = add(&w->kept, 1, 2 * sizeof *q);
            if (!q) return false;
            q[0] = p[2 * i], q[1] = p[2 * i + 1];
        }
    return true;
}

static bool put(list_t *out, uint32_t v)
{
    uint8_t b[5];
    int n = 0;
    for (; v > 127; v >>= 7) b[n++] = v | 128;
    b[n++] = v;
    uint8_t *p = add(out, n, 1);
    if (p) memcpy(p, b, n);
    return p;
}

// Simplifies a shape, and codes parts and points after what is in "out" already. False: nothing left, or no memory.
static bool encode(work_t *w, list_t *out, reader_t shape, int kind, bool area)
{
    w->kept.count = w->kept_parts.count = 0;
    for (pen_t pen = {.r = shape}; next_part(w, &pen);) {
        const uint32_t n = w->points.count;
        if (area && area2(w->points.data, n) < 2 * (kind == BUILDING ? 700 : 600)) continue; // square units of 0.5 m
        const size_t before = w->kept.count;
        if (!simplify(w, w->points.data, n, kind == BUILDING ? 3 : 2)) return !(w->failed = true);
        if (w->kept.count - before < (area ? 3 : 2)) {
            w->kept.count = before;
            continue;
        }
        uint32_t *end = add(&w->kept_parts, 1, sizeof *end);
        if (!end) return !(w->failed = true);
        *end = w->kept.count;
    }
    if (w->failed || w->kept_parts.count == 0) return false;
    bool ok = put(out, w->kept_parts.count);
    int32_t x = 0, y = 0;
    const int16_t *p = w->kept.data;
    const uint32_t *ends = w->kept_parts.data;
    for (size_t i = 0, at = 0; ok && i < w->kept_parts.count; i++) {
        ok = put(out, ends[i] - at);
        for (; ok && at < ends[i]; at++, p += 2) {
            const int32_t dx = p[0] - x, dy = p[1] - y;
            ok = put(out, (uint32_t)dx << 1 ^ (uint32_t)(dx >> 31)) && put(out, (uint32_t)dy << 1 ^ (uint32_t)(dy >> 31));
            x = p[0], y = p[1];
        }
    }
    if (!ok) w->failed = true;
    return ok;
}

// The fonts of the gauge have ASCII letters only: drop accents, then the rest.
static size_t latin(reader_t s, char *out, size_t room)
{
    static const char plain[] = // U+00C0 to U+017F
        "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty"
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
        "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    _Static_assert(sizeof plain == 193, "one letter each");
    size_t n = 0;
    while (s.at < s.end && n < room) {
        uint32_t c = *s.at++;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) c &= 0x3F >> more;
        for (; more > 0 && s.at < s.end; more--) c = c << 6 | (*s.at++ & 0x3F);
        if (c >= 0xC0 && c <= 0x17F) c = plain[c - 0xC0];
        else if (c == 0x2019) c = '\'';
        else if (c < 0x20 || c > 0x7E) c = ' ';
        if (c == ' ' && (n == 0 || out[n - 1] == ' ')) continue;
        out[n++] = c;
    }
    while (n > 0 && out[n - 1] == ' ') n--;
    return n;
}

static void add_name(work_t *w, reader_t text, reader_t shape)
{
    char name[63];
    const size_t n = latin(text, name, sizeof name), before = w->names.count;
    if (n == 0) return;
    uint8_t *p = add(&w->names, 1 + n, 1);
    if (!p) {
        w->failed = true;
        return;
    }
    p[0] = n, memcpy(p + 1, name, n);
    if (!encode(w, &w->names, shape, GREEN, false) || w->names.count > MVT_MAX_NAMES ||
        !is_new(w, (uint8_t *)w->names.data + before, w->names.count - before, KINDS)) w->names.count = before;
}

typedef enum { NO_LAYER, LANDCOVER, WATER_AREAS, WATERWAY, BUILDINGS, ROADS, ROAD_NAMES, POINTS } layer_t;

static int road_kind(reader_t class, bool ramp)
{
    static const struct { const char *name; uint8_t kind, ramp; } roads[] = {
        {"motorway", MOTORWAY, LINK}, {"trunk", TRUNK, LINK}, {"primary", PRIMARY, LINK}, {"secondary", SECONDARY, SECONDARY},
        {"tertiary", TERTIARY, TERTIARY}, {"minor", MINOR, MINOR}, {"service", SERVICE, SERVICE}, {"rail", RAIL, RAIL}};
    for (size_t i = 0; i < sizeof roads / sizeof *roads; i++)
        if (is(class, roads[i].name)) return ramp ? roads[i].ramp : roads[i].kind;
    return -1;
}

static bool contains(reader_t s, const char *text)
{
    const size_t n = strlen(text);
    for (; s.at && (size_t)(s.end - s.at) >= n; s.at++)
        if (memcmp(s.at, text, n) == 0) return true;
    return false;
}

static int place_kind(reader_t class)
{
    static const struct { const char *name; uint8_t blip; } places[] = {
        {"bank", BLIP_BANK}, {"atm", BLIP_BANK}, {"hospital", BLIP_HOSPITAL}, {"police", BLIP_POLICE}, {"fuel", BLIP_FUEL},
        {"fire_station", BLIP_FIRE}, {"pharmacy", BLIP_PHARMACY}, {"grocery", BLIP_GROCERY},
        {"car", BLIP_CAR}, {"lodging", BLIP_LODGING}, {"restaurant", BLIP_FOOD}, {"fast_food", BLIP_FOOD}, {"cafe", BLIP_CAFE},
        {"ice_cream", BLIP_CAFE}, {"bakery", BLIP_CAFE}, {"bar", BLIP_BAR}, {"beer", BLIP_BAR}, {"stadium", BLIP_SIGHT},
        {"museum", BLIP_SIGHT}, {"theatre", BLIP_SIGHT}, {"cinema", BLIP_SIGHT}, {"attraction", BLIP_SIGHT}, {"castle", BLIP_SIGHT},
        {"zoo", BLIP_SIGHT}, {"shop", BLIP_SHOP}, {"clothing_store", BLIP_SHOP}, {"alcohol_shop", BLIP_SHOP}, {"school", BLIP_SCHOOL},
        {"college", BLIP_SCHOOL}, {"university", BLIP_SCHOOL}, {"parking", BLIP_PARKING}};
    for (size_t i = 0; i < sizeof places / sizeof *places; i++)
        if (is(class, places[i].name)) return PLACES + places[i].blip;
    return -1;
}

static void add_feature(work_t *w, layer_t layer, reader_t r)
{
    static const reader_t none;
    reader_t shape = none, class = none, name = none, ref = none;
    bool ramp = false, tunnel = false, charger = false;
    int type = 0;
    const uint8_t *keys = w->keys.data;
    const value_t *values = w->values.data;
    while (r.at < r.end && !r.bad) {
        uint32_t key = varint(&r);
        if (key == FIELD(2, 2)) {
            for (reader_t t = sub(&r); t.at < t.end && !t.bad;) {
                uint32_t k = varint(&t), v = varint(&t);
                if (k >= w->keys.count || v >= w->values.count) continue;
                switch ((tag_t)keys[k]) {
                case CLASS: class = values[v].text; break;
                case SUBCLASS: charger = is(values[v].text, "charging_station"); break;
                case NAME: name = values[v].text; break;
                case REF: ref = values[v].text; break;
                case RAMP: ramp = values[v].number == 1; break;
                case BRUNNEL: tunnel = is(values[v].text, "tunnel"); break;
                default: break;
                }
            }
        } else if (key == FIELD(3, 0)) type = varint(&r);
        else if (key == FIELD(4, 2)) shape = sub(&r);
        else skip(&r, key);
    }
    if (r.bad) {
        w->failed = true;
        return;
    }
    if ((type < 2) != (layer == POINTS) || !shape.at) return;
    int kind = -1;
    switch (layer) {
    case LANDCOVER: kind = is(class, "wood") || is(class, "grass") ? GREEN : -1; break;
    case WATER_AREAS: kind = WATER; break;
    case BUILDINGS: kind = BUILDING; break;
    case WATERWAY: kind = STREAM; break;
    case POINTS: // there are too many parking lots without a name
        kind = place_kind(class);
        if (kind == PLACES + BLIP_PARKING && !name.at) kind = -1;
        if (charger) kind = PLACES + (contains(name, "Tesla") ? BLIP_TESLA : BLIP_CHARGE); // its class is fuel
        break;
    case ROADS: kind = tunnel && is(class, "rail") ? -1 : road_kind(class, ramp); break;
    default: break;
    }
    if (layer != ROAD_NAMES && (kind < 0 || (kind <= BUILDING) != (type == 3))) return;
    if (layer == ROAD_NAMES) {
        add_name(w, name.at ? name : ref, shape);
        return;
    }
    const size_t before = w->bytes.count;
    uint8_t *p = add(&w->bytes, 1, 1);
    if (!p) {
        w->failed = true;
        return;
    }
    *p = kind;
    feature_t *f = NULL;
    bool any;
    if (layer == POINTS) { // the tile beside has the points past the edge
        any = next_part(w, &(pen_t){.r = shape});
        const int16_t *at = w->points.data;
        any = any && at[0] >= 0 && at[0] < 4096 && at[1] >= 0 && at[1] < 4096;
        if (any && !(put(&w->bytes, 1) && put(&w->bytes, 1) && put(&w->bytes, 2 * at[0]) && put(&w->bytes, 2 * at[1]))) any = !(w->failed = true);
    } else any = encode(w, &w->bytes, shape, kind, kind <= BUILDING);
    if (any && !w->failed && is_new(w, (uint8_t *)w->bytes.data + before, w->bytes.count - before, kind)) {
        f = add(&w->features, 1, sizeof *f);
        if (f) *f = (feature_t){before, w->bytes.count - before, kind};
        else w->failed = true;
    }
    if (!f) w->bytes.count = before;
}

static void read_layer(work_t *w, reader_t all)
{
    static const struct { const char *name; layer_t layer; } layers[] = {
        {"landcover", LANDCOVER}, {"water", WATER_AREAS}, {"waterway", WATERWAY}, {"building", BUILDINGS},
        {"transportation", ROADS}, {"transportation_name", ROAD_NAMES}, {"poi", POINTS}};
    layer_t layer = NO_LAYER;
    w->keys.count = w->values.count = 0;
    reader_t r = all;
    while (r.at < r.end && !r.bad) {
        uint32_t key = varint(&r);
        if (key == FIELD(1, 2)) {
            reader_t name = sub(&r);
            for (size_t i = 0; i < sizeof layers / sizeof *layers; i++)
                if (is(name, layers[i].name)) layer = layers[i].layer;
        } else if (key == FIELD(3, 2)) {
            reader_t s = sub(&r);
            uint8_t *k = add(&w->keys, 1, 1);
            if (!k) { w->failed = true; return; }
            *k = is(s, "class") ? CLASS : is(s, "subclass") ? SUBCLASS : is(s, "ramp") ? RAMP : is(s, "brunnel") ? BRUNNEL : is(s, "name") ? NAME : is(s, "ref") ? REF : OTHER;
        } else if (key == FIELD(4, 2)) {
            value_t *v = add(&w->values, 1, sizeof *v);
            if (!v) { w->failed = true; return; }
            *v = (value_t){0};
            for (reader_t s = sub(&r); s.at < s.end && !s.bad;) {
                uint32_t type = varint(&s);
                if (type == FIELD(1, 2)) v->text = sub(&s);
                else if (type == FIELD(4, 0) || type == FIELD(5, 0) || type == FIELD(7, 0)) v->number = varint(&s);
                else if (type == FIELD(6, 0)) { uint64_t z = varint(&s); v->number = (int64_t)(z >> 1 ^ -(z & 1)); }
                else skip(&s, type);
            }
        } else skip(&r, key);
    }
    if (r.bad) w->failed = true;
    if (layer == NO_LAYER) return;
    for (r = all; r.at < r.end && !r.bad && !w->failed;) {
        uint32_t key = varint(&r);
        if (key == FIELD(2, 2)) add_feature(w, layer, sub(&r));
        else skip(&r, key);
    }
}

// By kind; the buildings the large ones first; else in the order of the file.
static int by_kind(const void *a, const void *b)
{
    const feature_t *p = a, *q = b;
    if (p->kind != q->kind) return p->kind - q->kind;
    if (p->kind == BUILDING && p->size != q->size) return p->size > q->size ? -1 : 1;
    return p->at < q->at ? -1 : 1;
}

mvt_t *mvt_new(bool joined)
{
    work_t *w = calloc(1, sizeof *w);
    if (w && joined) w->seen = calloc(SEEN, sizeof *w->seen);
    return w;
}

bool mvt_layer(mvt_t *w, const uint8_t *data, size_t size)
{
    read_layer(w, (reader_t){data, data + size, false});
    return !w->failed;
}

uint8_t *mvt_finish(mvt_t *w, int x, int y, size_t *tile, size_t *names)
{
    uint8_t *out = w->failed ? NULL : malloc(MVT_MAX_TILE + w->names.count);
    if (!out) return NULL;
    feature_t *f = w->features.data;
    if (w->features.count) qsort(f, w->features.count, sizeof *f, by_kind);
    // Buildings fill what the roads leave.
    size_t n = 4, budget = 4;
    for (size_t i = 0; i < w->features.count; i++) if (f[i].kind != BUILDING) budget += f[i].size;
    out[0] = x, out[1] = x >> 8, out[2] = y, out[3] = y >> 8;
    for (size_t i = 0; i < w->features.count; i++) {
        if (f[i].kind == BUILDING && (budget += f[i].size) > MVT_MAX_TILE) continue;
        if (n + f[i].size > MVT_MAX_TILE) continue;
        memcpy(out + n, (uint8_t *)w->bytes.data + f[i].at, f[i].size);
        n += f[i].size;
    }
    if (w->names.count) memcpy(out + n, w->names.data, w->names.count);
    *tile = n, *names = w->names.count;
    return out;
}

void mvt_free(mvt_t *w)
{
    if (!w) return;
    list_t *lists[] = {&w->keys, &w->values, &w->points, &w->kept, &w->kept_parts, &w->marks, &w->todo, &w->bytes, &w->features, &w->names};
    for (size_t i = 0; i < sizeof lists / sizeof *lists; i++) free(lists[i]->data);
    free(w->seen);
    free(w);
}
