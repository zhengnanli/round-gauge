#include "card.h"
#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "gunzip.h"
#include "mvt.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define FILES 8
#define ZOOM 14
#define SIDE (1 << ZOOM)
#define FIRST_ID ((((uint32_t)1 << 2 * ZOOM) - 1) / 3) // tiles of all lower zooms come first
#define CHUNK 4096 // the card controller cannot write to PSRAM: read through internal memory
#define MAX_PART (2 * 1024 * 1024)

typedef struct { uint8_t *data; size_t size; } bytes_t;
typedef struct {
    int file;
    uint8_t packed_tables, packed_tiles; // 1: plain, 2: gzip
    uint64_t leaves, tiles;              // where they start
    bytes_t root, leaf;                  // tables of contents, unpacked; leaf: the last one used
    uint64_t leaf_at;
    int x0, y0, width, height;
    uint8_t *there;                      // one bit for each tile
} map_file_t;

static map_file_t maps[FILES];
static int count;
static uint8_t *chunk;
static volatile bool ready;

static uint64_t u64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}
static int32_t i32(const uint8_t *p) { return (int32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24); }

static bytes_t load(int file, uint64_t at, uint64_t size, int packed)
{
    bytes_t b = {0};
    if (size == 0 || size > MAX_PART || at > INT32_MAX || lseek(file, at, SEEK_SET) != (off_t)at) return b;
    b.data = malloc(size), b.size = size;
    for (size_t done = 0; b.data && done < size;) {
        size_t want = size - done < CHUNK ? size - done : CHUNK;
        if (read(file, chunk, want) != (ssize_t)want) {
            free(b.data);
            return (bytes_t){0};
        }
        memcpy(b.data + done, chunk, want);
        done += want;
    }
    if (b.data && packed == 2) {
        uint8_t *plain = gunzip(b.data, b.size, &b.size);
        free(b.data);
        b.data = plain;
    }
    return b;
}

// A table of contents: the number of entries, then all steps of the tile numbers, all run
// lengths, all sizes, and all offsets. Run length 0: the entry is a further table.
typedef struct { const uint8_t *at, *end; } column_t;

static uint64_t varint(column_t *c)
{
    uint64_t v = 0;
    for (int shift = 0; c->at < c->end && shift < 64; shift += 7) {
        uint8_t b = *c->at++;
        v |= (uint64_t)(b & 127) << shift;
        if (b < 128) break;
    }
    return v;
}

typedef struct { uint64_t id, offset; uint32_t run, size; } entry_t;
typedef struct { column_t ids, runs, sizes, offsets; uint32_t left; entry_t last; } table_t;

static table_t table_open(bytes_t b)
{
    table_t t = {.ids = {b.data, b.data + b.size}};
    t.left = varint(&t.ids);
    if (t.left > b.size) t.left = 0;
    column_t c = t.ids;
    for (uint32_t i = 0; i < t.left; i++) varint(&c);
    t.runs = c;
    for (uint32_t i = 0; i < t.left; i++) varint(&c);
    t.sizes = c;
    for (uint32_t i = 0; i < t.left; i++) varint(&c);
    t.offsets = c;
    return t;
}

static bool table_next(table_t *t)
{
    if (t->left == 0) return false;
    t->left--;
    const uint64_t follows = t->last.offset + t->last.size, offset = (t->last.id += varint(&t->ids), varint(&t->offsets));
    t->last.run = varint(&t->runs), t->last.size = varint(&t->sizes);
    t->last.offset = offset ? offset - 1 : follows;
    return true;
}

// The tiles are numbered along a Hilbert curve.
static uint32_t tile_id(int x, int y)
{
    uint32_t d = 0;
    for (int s = SIDE / 2; s > 0; s /= 2) {
        const int rx = (x & s) > 0, ry = (y & s) > 0;
        d += (uint32_t)s * s * ((3 * rx) ^ ry);
        if (ry == 0) {
            if (rx) x = SIDE - 1 - x, y = SIDE - 1 - y;
            int t = x;
            x = y, y = t;
        }
    }
    return FIRST_ID + d;
}

static void tile_place(uint32_t d, int *px, int *py)
{
    int x = 0, y = 0;
    for (int s = 1; s < SIDE; s *= 2, d /= 4) {
        const int rx = 1 & (d / 2), ry = 1 & (d ^ rx);
        if (ry == 0) {
            if (rx) x = s - 1 - x, y = s - 1 - y;
            int t = x;
            x = y, y = t;
        }
        x += s * rx, y += s * ry;
    }
    *px = x, *py = y;
}

static void note(map_file_t *m, bytes_t table, int depth)
{
    for (table_t t = table_open(table); table_next(&t);) {
        if (t.last.run == 0) {
            if (depth == 3) continue;
            bytes_t leaf = load(m->file, m->leaves + t.last.offset, t.last.size, m->packed_tables);
            if (leaf.data) note(m, leaf, depth + 1);
            free(leaf.data);
            continue;
        }
        for (uint64_t id = t.last.id; id < t.last.id + t.last.run; id++) {
            if (id < FIRST_ID || id - FIRST_ID >= (uint32_t)SIDE * SIDE) break;
            int x, y;
            tile_place(id - FIRST_ID, &x, &y);
            x -= m->x0, y -= m->y0;
            if (x >= 0 && y >= 0 && x < m->width && y < m->height) m->there[(y * m->width + x) / 8] |= 1 << (y * m->width + x) % 8;
        }
    }
}

static int column(int32_t e7) { return (e7 / 1e7 + 180) / 360 * SIDE; }
static int row(int32_t e7)
{
    double a = e7 / 1e7 * M_PI / 180;
    return (1 - log(tan(a) + 1 / cos(a)) / M_PI) / 2 * SIDE;
}

static void release(map_file_t *m)
{
    if (m->file >= 0) close(m->file);
    free(m->root.data), free(m->leaf.data), free(m->there);
}

static bool open_map(const char *path)
{
    map_file_t m = {.file = open(path, O_RDONLY)};
    if (m.file < 0) return false;
    bytes_t h = load(m.file, 0, 127, 1);
    bool ok = h.data && memcmp(h.data, "PMTiles\3", 8) == 0 && h.data[99] == 1 && h.data[100] <= ZOOM && h.data[101] >= ZOOM;
    if (ok) {
        m.packed_tables = h.data[97], m.packed_tiles = h.data[98];
        ok = (m.packed_tables == 1 || m.packed_tables == 2) && (m.packed_tiles == 1 || m.packed_tiles == 2);
        m.leaves = u64(h.data + 40), m.tiles = u64(h.data + 56);
        // The bounds are of the map data; a tile more on all sides for rounding
        m.x0 = column(i32(h.data + 102)) - 1, m.y0 = row(i32(h.data + 114)) - 1;
        m.width = column(i32(h.data + 110)) + 2 - m.x0, m.height = row(i32(h.data + 106)) + 2 - m.y0;
        ok = ok && m.width > 0 && m.height > 0 && m.width <= SIDE + 3 && m.height <= SIDE + 3;
    }
    if (ok) {
        m.root = load(m.file, u64(h.data + 8), u64(h.data + 16), m.packed_tables);
        m.there = calloc((size_t)m.width * m.height / 8 + 1, 1);
        ok = m.root.data && m.there;
    }
    free(h.data);
    if (!ok) {
        release(&m);
        return false;
    }
    note(&m, m.root, 0);
    maps[count++] = m;
    return true;
}

int card_open(const char *folder)
{
    card_close();
    for (; count > 0; count--) release(&maps[count - 1]);
    if (!chunk) {
#ifdef ESP_PLATFORM
        chunk = heap_caps_malloc(CHUNK, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
#else
        chunk = malloc(CHUNK);
#endif
        if (!chunk) return 0;
    }
    DIR *d = opendir(folder);
    if (!d) return 0;
    for (struct dirent *e; count < FILES && (e = readdir(d));) {
        const char *end = strrchr(e->d_name, '.');
        char path[300];
        if (e->d_name[0] == '.' || !end || strcasecmp(end, ".pmtiles") != 0) continue;
        if (snprintf(path, sizeof path, "%s/%s", folder, e->d_name) < (int)sizeof path) open_map(path);
    }
    closedir(d);
    ready = count > 0;
    return count;
}

void card_close(void) { ready = false; } // the memory stays: another task may be looking at it

static bool has(const map_file_t *m, int x, int y)
{
    x -= m->x0, y -= m->y0;
    return x >= 0 && y >= 0 && x < m->width && y < m->height && m->there[(y * m->width + x) / 8] >> (y * m->width + x) % 8 & 1;
}

bool card_has(int x, int y)
{
    if (ready)
        for (int i = 0; i < count; i++)
            if (has(&maps[i], x, y)) return true;
    return false;
}

static bool find(bytes_t table, uint32_t id, entry_t *found)
{
    bool any = false;
    for (table_t t = table_open(table); table_next(&t) && t.last.id <= id;) *found = t.last, any = true;
    return any && (found->run == 0 || id < found->id + found->run);
}

static bytes_t read_tile(map_file_t *m, uint32_t id)
{
    entry_t e;
    if (!find(m->root, id, &e)) return (bytes_t){0};
    for (int depth = 0; e.run == 0; depth++) {
        if (!m->leaf.data || m->leaf_at != e.offset) {
            free(m->leaf.data);
            m->leaf = load(m->file, m->leaves + e.offset, e.size, m->packed_tables);
            m->leaf_at = e.offset;
        }
        if (depth == 3 || !m->leaf.data || !find(m->leaf, id, &e)) return (bytes_t){0};
    }
    return load(m->file, m->tiles + e.offset, e.size, m->packed_tiles);
}

uint8_t *card_read(int x, int y, size_t *tile, size_t *names)
{
    if (!ready) return NULL;
    bytes_t all = {0};
    int parts = 0;
    for (int i = 0; i < count; i++) {
        if (!has(&maps[i], x, y)) continue;
        bytes_t b = read_tile(&maps[i], tile_id(x, y));
        uint8_t *more = b.data ? realloc(all.data, all.size + b.size + 1) : NULL;
        if (!more) {
            free(all.data), free(b.data);
            return NULL;
        }
        memcpy(more + all.size, b.data, b.size); // two vector tiles in a row are a vector tile
        all.data = more, all.size += b.size, parts++;
        free(b.data);
    }
    uint8_t *out = all.data ? mvt_convert(all.data, all.size, x, y, parts > 1, tile, names) : NULL;
    free(all.data);
    return out;
}
