#include "raster.h"
#include "fetch.h"
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "map.h"

#define N MAP_SIZE
#define MAX_EDGES 6000
#define FULL 1024   // an area covers the whole pixel
#define ARC 128

typedef struct { float x, y0, y1, slope; int16_t next, way; } edge_t; // x at y0; y0 < y1; way: 1 down, -1 up

struct raster {
    uint16_t *fb;
    int top, bottom;
    edge_t *edges; // in external memory
    int edge_count;
    point_t ring_start, ring_last;
    float area_top, area_bottom;
    int left, right;         // of the part that is drawn
    int width, stride;       // of the picture; pixels from one row to the next in memory
    int16_t *from, *to;      // the pixels of each row that count
    struct turner *turner;   // see raster_turn()
    int16_t starts[RASTER_ROWS], change[MAP_WIDE + 2]; // change: of the coverage, from one pixel to the next
};

static int16_t row_from[N], row_to[N]; // the glass is round
static float arc[ARC + 2];             // half width of a circle of radius 1 at height i / ARC

// alpha 0 to 32
static inline uint16_t blend(uint16_t under, uint16_t over, uint32_t alpha)
{
    uint32_t u = (under | (uint32_t)under << 16) & 0x07E0F81F, o = (over | (uint32_t)over << 16) & 0x07E0F81F;
    u = (u + ((o - u) * alpha >> 5)) & 0x07E0F81F;
    return u | u >> 16;
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int up(float v) { int i = (int)v; return i + (v > i); } // like ceilf, without a call

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_heap_caps.h"
#define FAST_MEMORY(size) heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
#define FAST __attribute__((noinline)) IRAM_ATTR // the memory for programs is as slow as that of the pictures
#else
#define FAST_MEMORY(size) malloc(size)
#define FAST __attribute__((noinline))
#endif

static inline void fill(uint16_t *p, int n, uint16_t color)
{
    if (n > 0 && ((uintptr_t)p & 2)) *p++ = color, n--;
    const uint32_t two = color | (uint32_t)color << 16;
    for (; n >= 2; n -= 2, p += 2) *(uint32_t *)p = two;
    if (n > 0) *p = color;
}

static void turner_new(raster_t *r);

static raster_t *new_raster(void)
{
    raster_t *r = calloc(1, sizeof *r);
    edge_t *edges = malloc(MAX_EDGES * sizeof *edges);
    if (!r || !edges) abort();
    r->edges = edges;
    for (int y = 0; y < N; y++) {
        float dy = y + 0.5f - N / 2, h = sqrtf(N / 2 * (N / 2) - dy * dy);
        row_from[y] = N / 2 - h > 0 ? N / 2 - h : 0;
        row_to[y] = N / 2 + h + 1 < N ? N / 2 + h + 1 : N;
    }
    for (int i = 0; i <= ARC; i++) arc[i] = sqrtf(1 - (float)i * i / (ARC * ARC));
    r->width = N;
    r->from = malloc(2 * MAP_WIDE * sizeof *r->from);
    if (!r->from) abort();
    r->to = r->from + MAP_WIDE;
    return r;
}

raster_t *raster_new(void)
{
    raster_t *r = new_raster();
    turner_new(r); // now, while there is fast memory
    return r;
}

raster_t *raster_new_wide(void)
{
    raster_t *r = new_raster();
    r->width = MAP_WIDE;
    return r;
}

void raster_reach(int top, int bottom, int *left, int *right)
{
    int y = clampi(N / 2, top, bottom - 1); // the widest of these rows
    *left = row_from[y], *right = row_to[y];
}

void raster_over(raster_t *r, uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    r->left = left, r->right = right;
    r->fb = pixels, r->stride = stride, r->top = top, r->bottom = bottom;
    for (int y = top; y < bottom; y++) {
        r->from[y] = left, r->to[y] = right;
        if (r->width != N) continue;
        r->from[y] = clampi(row_from[y], left, right), r->to[y] = clampi(row_to[y], r->from[y], right);
        fill(pixels + y * stride + left, r->from[y] - left, 0), fill(pixels + y * stride + r->to[y], right - r->to[y], 0);
    }
    r->edge_count = 0;
    r->area_top = r->width, r->area_bottom = 0;
}

void raster_ground(raster_t *r, uint16_t color)
{
    for (int y = r->top; y < r->bottom; y++) fill(r->fb + y * r->stride + r->from[y], r->to[y] - r->from[y], color);
}

void raster_begin(raster_t *r, uint16_t *pixels, int top, int bottom, uint16_t background)
{
    raster_over(r, pixels, r->width, 0, r->width, top, bottom);
    raster_ground(r, background);
}

static inline uint32_t spread(uint32_t color) { return (color | color << 16) & 0x07E0F81F; }

// Between four pixels: fu and fv, 0 to 31, to the right and down
static inline uint16_t mix(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t fu, uint32_t fv)
{
    const uint32_t both = fu * fv >> 5;
    const uint32_t m = ((spread(a) * (32 - fu - fv + both) + spread(b) * (fu - both) + spread(c) * (fv - both) + spread(d) * both) >> 5) & 0x07E0F81F;
    return m | m >> 16;
}

// Much of the map has one color. For blocks of 8 x 8 pixels it is kept apart, so that the picture itself, which is in slow
// memory, does not have to be read there.
#define FLAT_SIZE (MAP_WIDE / 8)
#define NOT_FLAT 1

void raster_flat(const uint16_t *wide, uint16_t *flat)
{
    for (int by = 0; by < FLAT_SIZE; by++)
        for (int bx = 0; bx < FLAT_SIZE; bx++) {
            const uint16_t *p = wide + by * 8 * MAP_WIDE + bx * 8, color = *p;
            bool same = bx < FLAT_SIZE - 1 && by < FLAT_SIZE - 1; // with the neighbors that the last pixels are mixed with
            for (int y = 0; same && y < 9; y++) for (int x = 0; x < 9; x++) same &= p[y * MAP_WIDE + x] == color;
            flat[by * FLAT_SIZE + bx] = same ? color : NOT_FLAT;
        }
}

typedef struct { int32_t u, v, du, dv; } walk_t; // through the wide picture, 1/65536 of a pixel

#if CONFIG_IDF_TARGET_ESP32S3
#define EIGHT 1
// Eight pixels at once: their neighbors come one by one, the mixing is done with the vector instructions of the processor.
typedef struct __attribute__((aligned(16))) {
    uint32_t above[8], below[8]; // two pixels side by side in each, the left one in the low half
    uint16_t u[8], v[8];         // where between them, 1/65536
    uint16_t parts[4][8];
} eight_t;
typedef uint32_t __attribute__((may_alias)) pair_t; // the processor reads them from odd places too

static __attribute__((always_inline)) inline void mix_eight(eight_t *e, pair_t *to)
{
    static DRAM_ATTR const uint16_t __attribute__((aligned(16))) numbers[4][8] = {
        {1, 1, 1, 1, 1, 1, 1, 1}, {2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048},
        {0x7E0, 0x7E0, 0x7E0, 0x7E0, 0x7E0, 0x7E0, 0x7E0, 0x7E0}, {31, 31, 31, 31, 31, 31, 31, 31}};
    void *p = e;
    const void *n = numbers;
    // q0 to q3: the four neighbors, q5: to the right, q6: down, q7: the result, 16 bits each. Down first, then to the right
    #define MIX "ee.vsubs.s16 q2, q2, q0\n ee.vsubs.s16 q3, q3, q1\n ee.vmul.s16 q2, q2, q6\n ee.vmul.s16 q3, q3, q6\n" \
                "ee.vadds.s16 q0, q0, q2\n ee.vadds.s16 q1, q1, q3\n ee.vsubs.s16 q1, q1, q0\n ee.vmul.s16 q1, q1, q5\n ee.vadds.s16 q0, q0, q1\n"
    #define AGAIN "addi %0, %0, -64\n ee.vld.128.ip q0, %0, 16\n ee.vld.128.ip q1, %0, 16\n ee.vld.128.ip q2, %0, 16\n ee.vld.128.ip q3, %0, 16\n" \
                  "ee.vld.128.ip q4, %1, 16\n ee.andq q0, q0, q4\n ee.andq q1, q1, q4\n ee.andq q2, q2, q4\n ee.andq q3, q3, q4\n"
    __asm__ volatile(
        "ee.vld.128.ip q0, %0, 16\n ee.vld.128.ip q1, %0, 16\n ee.vld.128.ip q2, %0, 16\n ee.vld.128.ip q3, %0, 16\n"
        "ee.vunzip.16 q0, q1\n ee.vunzip.16 q2, q3\n"
        "ee.vld.128.ip q4, %1, 16\n ssai 11\n"
        "ee.vld.128.ip q5, %0, 16\n ee.vld.128.ip q6, %0, 16\n ee.vmul.u16 q5, q5, q4\n ee.vmul.u16 q6, q6, q4\n"
        "ee.vst.128.ip q0, %0, 16\n ee.vst.128.ip q1, %0, 16\n ee.vst.128.ip q2, %0, 16\n ee.vst.128.ip q3, %0, 16\n"
        "ee.vmul.u16 q0, q0, q4\n ee.vmul.u16 q1, q1, q4\n ee.vmul.u16 q2, q2, q4\n ee.vmul.u16 q3, q3, q4\n" // red
        "ee.vld.128.ip q4, %1, 16\n ssai 5\n" MIX "ssai 0\n ee.vmul.u16 q7, q0, q4\n ssai 5\n"
        AGAIN MIX "ee.andq q0, q0, q4\n ee.orq q7, q7, q0\n" // green, stays at its place
        AGAIN MIX "ee.orq q7, q7, q0\n"                      // blue
        // From memory it would have to wait for the store
        "ee.movi.32.a q7, %0, 0\n ee.movi.32.a q7, %1, 1\n s32i %0, %2, 0\n s32i %1, %2, 4\n"
        "ee.movi.32.a q7, %0, 2\n ee.movi.32.a q7, %1, 3\n s32i %0, %2, 8\n s32i %1, %2, 12\n" : "+&r"(p), "+&r"(n) : "r"(to) : "memory");
}

// Not a part of turn_row(): there the compiler runs out of registers, and it takes twice as long
static FAST void turn_eight(uint16_t *to, const uint16_t *part, int stride, int32_t x, int32_t y, int32_t du, int32_t dv)
{
    eight_t e;
    #define ONE(i) { \
        const uint16_t *p = part + (y >> 16) * stride + (x >> 16); \
        e.above[i] = *(const pair_t *)p, e.below[i] = *(const pair_t *)(p + stride), e.u[i] = x, e.v[i] = y, x += du, y += dv; \
        __asm__ volatile("" : "+r"(x), "+r"(y)); }
    ONE(0) ONE(1) ONE(2) ONE(3) ONE(4) ONE(5) ONE(6) ONE(7)
    mix_eight(&e, (pair_t *)to);
}
#endif

// Functions of their own: so all of the values stay in registers, which makes them a third faster.
// flat: only those that the block needs, NEAR in a row.
#define NEAR 7
// part: a piece of the wide picture. It begins at base_u, base_v, and its rows are stride pixels long.
static FAST void turn_row(uint16_t *to, const uint16_t *end, const uint16_t *part, int stride, const uint16_t *flat, const walk_t *w, int32_t base_u, int32_t base_v)
{
    int32_t u = w->u, v = w->v;
    const int32_t du = w->du, dv = w->dv;
    while (to < end) {
        const uint16_t *stop = end;
        if (end - to >= 8) {
            // Eight pixels in one block, or in two side by side, which are a rectangle: nothing else is between them
            const int first = (v >> 19) * NEAR + (u >> 19), last = ((v + 7 * dv) >> 19) * NEAR + ((u + 7 * du) >> 19), step = last - first;
            const uint32_t color = flat ? flat[first] : NOT_FLAT;
            if (color != NOT_FLAT && color == flat[last] && (step == 0 || step == 1 || step == -1 || step == NEAR || step == -NEAR)) {
                to[0] = color, to[1] = color, to[2] = color, to[3] = color, to[4] = color, to[5] = color, to[6] = color, to[7] = color;
                to += 8, u += 8 * du, v += 8 * dv;
                continue;
            }
            stop = to + 8;
        }
        int32_t x = u - base_u, y = v - base_v;
        u += (stop - to) * du, v += (stop - to) * dv;
#ifdef EIGHT
        if (stop - to == 8) {
            turn_eight(to, part, stride, x, y, du, dv);
            to = (uint16_t *)stop;
            continue;
        }
#endif
        for (; to < stop; to++, x += du, y += dv) {
            const uint16_t *p = part + (y >> 16) * stride + (x >> 16);
            *to = mix(p[0], p[1], p[stride], p[stride + 1], x >> 11 & 31, y >> 11 & 31);
        }
    }
}

// The glass in blocks of 16 x 20 pixels. The part of the wide picture for a block comes into fast memory while the block
// before is drawn. Reading the wide picture pixel by pixel takes longer than all the rest.
#define BLOCK_WIDTH 16
#define BLOCK_ROWS 20
typedef struct {
    int left, top, rows;
    int16_t from[BLOCK_ROWS], to[BLOCK_ROWS];
    int u, v, width, height;      // the part of the wide picture
    uint16_t flat[NEAR * NEAR];   // of this part
    int32_t color;                // -1: not all of one
    int flat_at;                  // where the one at 0, 0 of the wide picture would be, before flat[]
    bool near, fetched;
    uint16_t *memory;
} block_t;

struct turner {
    fetch_t *fetch;
    block_t block[2];
};

static void turner_new(raster_t *r)
{
    r->turner = calloc(1, sizeof *r->turner);
    if (!r->turner) abort();
    r->turner->fetch = fetch_new();
    for (int i = 0; i < 2; i++) if (!(r->turner->block[i].memory = FAST_MEMORY(FETCH_ROWS * FETCH_ROWS * sizeof(uint16_t)))) abort();
}

// Returns false if nothing of it can be seen
static FAST bool block_prepare(block_t *b, const raster_t *r, const uint16_t *flat, const layer_t *over, float u, float v, float along, float down)
{
    bool any = false;
    for (int i = 0; i < b->rows; i++) {
        const int y = b->top + i;
        int x0 = b->left > r->from[y] ? b->left : r->from[y], x1 = b->left + BLOCK_WIDTH < r->to[y] ? b->left + BLOCK_WIDTH : r->to[y];
        for (int k = 0; over && k < 2; k++) { // not where a sign hides it
            const int from = over->solid[y][k].from, to = over->solid[y][k].to;
            if (x0 >= from && x0 < to) x0 = to;
            if (x1 > from && x1 <= to) x1 = from;
        }
        b->from[i] = x0, b->to[i] = x1;
        any |= x0 < x1;
    }
    if (!any) return false;
    // Its corners in the wide picture
    const float x = b->left, y = b->top, w = BLOCK_WIDTH, h = b->rows;
    const float cu = u + x * along - y * down - 0.5f, cv = v + x * down + y * along - 0.5f;
    const float au = w * along, av = w * down, bu = -h * down, bv = h * along;
    const int u0 = clampi(cu + (au < 0 ? au : 0) + (bu < 0 ? bu : 0), 0, MAP_WIDE - 2), v0 = clampi(cv + (av < 0 ? av : 0) + (bv < 0 ? bv : 0), 0, MAP_WIDE - 2);
    const int u1 = clampi(cu + (au > 0 ? au : 0) + (bu > 0 ? bu : 0) + 2, u0 + 1, MAP_WIDE - 1), v1 = clampi(cv + (av > 0 ? av : 0) + (bv > 0 ? bv : 0) + 2, v0 + 1, MAP_WIDE - 1);
    b->u = u0 & ~1, b->v = v0, b->width = (u1 - b->u + 2) & ~1, b->height = v1 - v0 + 1;
    if (b->u + b->width > MAP_WIDE) b->u = MAP_WIDE - b->width;
    const int i0 = u0 >> 3, j0 = v0 >> 3, i1 = u1 >> 3, j1 = v1 >> 3;
    b->color = flat[j0 * FLAT_SIZE + i0];
    b->near = i1 - i0 < NEAR && j1 - j0 < NEAR; // always so, unless the wide picture is much finer than the glass
    b->flat_at = j0 * NEAR + i0;
    for (int j = j0; b->near && j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            const uint16_t color = b->flat[(j - j0) * NEAR + i - i0] = flat[j * FLAT_SIZE + i];
            if (color != b->color) b->color = -1;
        }
    if (!b->near) b->color = -1;
    if (b->color == NOT_FLAT) b->color = -1;
    return true;
}

static FAST void block_draw(const block_t *b, raster_t *r, const uint16_t *wide, float u, float v, float along, float down)
{
    const uint16_t *flat = b->near ? b->flat - b->flat_at : NULL;
    walk_t w = {0, 0, along * 65536, down * 65536};
    for (int i = 0; i < b->rows; i++) {
        const int y = b->top + i, x0 = b->from[i], x1 = b->to[i];
        if (x0 >= x1) continue;
        uint16_t *row = r->fb + y * r->stride;
        if (b->color >= 0) {
            fill(row + x0, x1 - x0, b->color);
            continue;
        }
        const float dx = x0 + 0.5f, dy = y + 0.5f;
        w.u = (u + dx * along - dy * down - 0.5f) * 65536, w.v = (v + dx * down + dy * along - 0.5f) * 65536;
        if (b->fetched) turn_row(row + x0, row + x1, b->memory, b->width, flat, &w, b->u << 16, b->v << 16);
        else turn_row(row + x0, row + x1, wide, MAP_WIDE, flat, &w, 0, 0);
    }
}

void raster_turn(raster_t *r, const uint16_t *wide, const uint16_t *flat, const layer_t *over, float u, float v, float along, float down)
{
    struct turner *t = r->turner;
    block_t *now = &t->block[0], *next = &t->block[1];
    bool have = false;
    for (int top = r->top; top < r->bottom; top += BLOCK_ROWS)
        for (int left = r->left & ~(BLOCK_WIDTH - 1); left < r->right; left += BLOCK_WIDTH) {
            next->left = left, next->top = top, next->rows = r->bottom - top < BLOCK_ROWS ? r->bottom - top : BLOCK_ROWS;
            if (!block_prepare(next, r, flat, over, u, v, along, down)) continue;
            if (have && now->fetched) fetch_wait(t->fetch);
            next->fetched = next->color < 0 && next->width <= FETCH_ROWS && next->height <= FETCH_ROWS;
            if (next->fetched) fetch_start(t->fetch, next->memory, wide + next->v * MAP_WIDE + next->u, MAP_WIDE, next->width, next->height);
            if (have) block_draw(now, r, wide, u, v, along, down);
            block_t *swap = now;
            now = next, next = swap, have = true;
        }
    if (!have) return;
    if (now->fetched) fetch_wait(t->fetch);
    block_draw(now, r, wide, u, v, along, down);
}

// A thick line with round ends: where a row cuts it. The shape is convex.
typedef struct {
    point_t a, b;
    float r, inverse;       // of the ends
    float slope;            // of the sides, dx / dy
    struct { float x, y0, y1; } side[2]; // x at y0
} capsule_t;

static void capsule(capsule_t *c, point_t a, point_t b, point_t across, float r)
{
    *c = (capsule_t){.a = a, .b = b, .r = r, .inverse = 1 / r};
    const float dy = b.y - a.y;
    if (fabsf(dy) > 1e-3f) c->slope = (b.x - a.x) / dy;
    for (int i = 0; i < 2; i++) {
        const float s = i ? r : -r, ay = a.y + s * across.y, by = b.y + s * across.y;
        const bool down = dy > 0;
        c->side[i].x = (down ? a.x : b.x) + s * across.x;
        c->side[i].y0 = down ? ay : by;
        c->side[i].y1 = fabsf(dy) > 1e-3f ? (down ? by : ay) : -1e9f;
    }
}

static inline bool capsule_row(const capsule_t *c, float y, float *from, float *to)
{
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 2; i++) {
        const point_t end = i ? c->b : c->a;
        const float u = fabsf(y - end.y) * c->inverse * ARC;
        if (u >= ARC) continue;
        const int k = (int)u;
        const float h = c->r * (arc[k] + (arc[k + 1] - arc[k]) * (u - k));
        if (end.x - h < lo) lo = end.x - h;
        if (end.x + h > hi) hi = end.x + h;
    }
    for (int i = 0; i < 2; i++) {
        if (y < c->side[i].y0 || y > c->side[i].y1) continue;
        const float x = c->side[i].x + (y - c->side[i].y0) * c->slope;
        if (x < lo) lo = x;
        if (x > hi) hi = x;
    }
    *from = lo, *to = hi;
    return lo <= hi;
}

void raster_line(raster_t *ra, point_t a, point_t b, float width, uint16_t color)
{
    const float r = width / 2, outer = r + 0.5f, inner = r - 0.5f;
    const float y0 = (a.y < b.y ? a.y : b.y) - outer, y1 = (a.y < b.y ? b.y : a.y) + outer;
    if (y1 <= ra->top || y0 >= ra->bottom) return;
    if ((a.x < b.x ? b.x : a.x) < -outer || (a.x < b.x ? a.x : b.x) > ra->width + outer) return;
    const int top = y0 > ra->top ? (int)y0 : ra->top, bottom = y1 < ra->bottom ? up(y1) : ra->bottom;
    const float dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
    const float scale = length2 > 0 ? 1 / sqrtf(length2) : 0, half = 0.5f / r;
    const point_t across = {-dy * scale, dx * scale};
    capsule_t out, in;
    capsule(&out, a, b, across, outer);
    if (inner > 0) capsule(&in, a, b, across, inner);
    for (int y = top; y < bottom; y++) {
        const float cy = y + 0.5f, py = cy - a.y;
        const int left = ra->from[y], right = ra->to[y];
        float from, to, solid_from, solid_to;
        if (!capsule_row(&out, cy, &from, &to) || to <= left || from >= right) continue;
        int x = from > left ? (int)from : left;
        const int end = to < right ? up(to) : right;
        int solid = end, solid_end = end;
        if (inner > 0 && capsule_row(&in, cy, &solid_from, &solid_to)) {
            solid = solid_from - 0.5f > x ? up(solid_from - 0.5f) : x;
            if (solid > end) solid = end;
            solid_end = clampf(solid_to + 0.5f, solid, end);
        }
        uint16_t *row = ra->fb + y * ra->stride;
        for (; x < end; x++) {
            if (x == solid && solid < solid_end) {
                fill(row + x, solid_end - x, color);
                x = solid_end;
                if (x == end) break;
            }
            const float px = x + 0.5f - a.x, along = px * dx + py * dy;
            float d;
            if (along >= 0 && along <= length2) {
                d = fabsf(px * across.x + py * across.y);
            } else { // near the rim, the distance is close to (d * d + r * r) / 2r
                const float ex = along < 0 ? px : px - dx, ey = along < 0 ? py : py - dy;
                d = (ex * ex + ey * ey + r * r) * half;
            }
            const float alpha = outer - d;
            if (alpha > 0) row[x] = alpha >= 1 ? color : blend(row[x], color, (uint32_t)(alpha * 32));
        }
    }
}

static inline uint16_t packed(uint32_t p) { return (p >> 8 & 0xF800) | (p >> 5 & 0x07E0) | (p >> 3 & 0x1F); }

#define SOLID 48 // shorter ones are not worth it

void raster_layer_rows(layer_t *l, int top, int bottom)
{
    for (int y = top; y < bottom; y++) {
        const uint32_t *row = l->pixels + y * N;
        int from = 0, to = N, runs = 0;
        while (from < to && !(row[from] >> 24)) from++;
        while (to > from && !(row[to - 1] >> 24)) to--;
        l->from[y] = from, l->to[y] = to;
        for (int x = from; x < to && runs < 2;) {
            const int start = x;
            while (x < to && row[x] >> 24 == 255) l->colors[y * N + x] = packed(row[x]), x++;
            if (x - start >= SOLID) l->solid[y][runs].from = start, l->solid[y][runs++].to = x;
            x++;
        }
        for (; runs < 2; runs++) l->solid[y][runs].from = l->solid[y][runs].to = to;
    }
}

static void layer_part(uint16_t *to, const uint32_t *from, const uint32_t *end)
{
    for (; from < end; from++, to++) {
        const uint32_t p = *from, alpha = p >> 24;
        if (alpha) *to = alpha == 255 ? packed(p) : blend(*to, packed(p), (alpha + 4) >> 3);
    }
}

void raster_layer(raster_t *r, const layer_t *l)
{
    for (int y = r->top; y < r->bottom; y++) {
        const int right = l->to[y] < r->to[y] ? l->to[y] : r->to[y];
        int x = l->from[y] > r->from[y] ? l->from[y] : r->from[y];
        const uint32_t *row = l->pixels + y * N;
        uint16_t *to = r->fb + y * r->stride;
        for (int i = 0; i < 2 && x < right; i++) {
            const int a = clampi(l->solid[y][i].from, x, right), b = clampi(l->solid[y][i].to, a, right);
            layer_part(to + x, row + x, row + a);
            memcpy(to + a, l->colors + y * N + a, (b - a) * sizeof *to);
            x = b;
        }
        if (x < right) layer_part(to + x, row + x, row + right);
    }
}

void raster_sign(raster_t *ra, point_t p, const uint8_t *alpha, int size, uint16_t color)
{
    const float left = p.x - size / 2.0f, top = p.y - size / 2.0f;
    const int x0 = floorf(left), y0 = floorf(top);
    const uint32_t fx = (left - x0) * 16, fy = (top - y0) * 16; // the sign lies between the pixels
    for (int y = clampi(y0, ra->top, ra->bottom); y < clampi(y0 + size + 1, ra->top, ra->bottom); y++)
        for (int x = clampi(x0, ra->from[y], ra->to[y]); x < clampi(x0 + size + 1, ra->from[y], ra->to[y]); x++) {
            const int i = x - x0, j = y - y0;
            #define AT(i, j) ((i) >= 0 && (i) < size && (j) >= 0 && (j) < size ? alpha[(j) * size + (i)] : 0u)
            const uint32_t a = (AT(i, j) * (16 - fx) + AT(i - 1, j) * fx) * (16 - fy) + (AT(i, j - 1) * (16 - fx) + AT(i - 1, j - 1) * fx) * fy;
            uint16_t *to = ra->fb + y * ra->stride + x;
            if (a) *to = blend(*to, color, (a + 1024) >> 11);
        }
}

void raster_picture(raster_t *ra, int x, int y, const uint16_t *colors, const uint8_t *alpha, int width, int height)
{
    x -= width / 2, y -= height / 2;
    for (int j = clampi(y, ra->top, ra->bottom); j < clampi(y + height, ra->top, ra->bottom); j++)
        for (int i = clampi(x, ra->from[j], ra->to[j]); i < clampi(x + width, ra->from[j], ra->to[j]); i++) {
            const int k = (j - y) * width + i - x;
            uint16_t *to = ra->fb + j * ra->stride + i;
            if (alpha[k]) *to = blend(*to, colors[k], (alpha[k] + 4) >> 3);
        }
}

static inline void add_edge(raster_t *r, point_t a, point_t b)
{
    if (a.y == b.y || r->edge_count == MAX_EDGES) return;
    const int way = a.y < b.y ? 1 : -1;
    if (way < 0) { point_t t = a; a = b, b = t; }
    if (b.y <= r->top || a.y >= r->bottom) return;
    r->edges[r->edge_count++] = (edge_t){a.x, a.y, b.y, (b.x - a.x) / (b.y - a.y), -1, way};
    if (a.y < r->area_top) r->area_top = a.y;
    if (b.y > r->area_bottom) r->area_bottom = b.y;
}

void raster_area_point(raster_t *r, point_t p, int first)
{
    if (first) add_edge(r, r->ring_last, r->ring_start), r->ring_start = p;
    else add_edge(r, r->ring_last, p);
    r->ring_last = p;
}

// An edge crosses a row from x = a to b, over the height h (FULL: the whole row). All to the right of it is covered.
static inline void cross_row(int16_t *change, float a, float b, float h)
{
    if (a > b) { float t = a; a = b, b = t; }
    const int first = (int)a, last = (int)b;
    if (first == last) {
        const int here = h * (1 - ((a + b) * 0.5f - first)), all = h;
        change[first] += here, change[first + 1] += all - here;
        return;
    }
    const float per_pixel = h / (b - a);
    float right = first + 1 - a, done = per_pixel * right; // height that the edge has passed at the end of the pixel
    int before = done * right * 0.5f;                      // coverage of the pixel
    change[first] += before;
    for (int x = first + 1; x < last; x++) {
        const int now = done + per_pixel * 0.5f;
        change[x] += now - before;
        before = now, done += per_pixel;
    }
    const float left = b - last;
    const int now = done + per_pixel * left * (1 - left * 0.5f);
    change[last] += now - before, change[last + 1] += (int)h - now;
}

void raster_area_fill(raster_t *r, uint16_t color)
{
    add_edge(r, r->ring_last, r->ring_start);
    r->ring_last = r->ring_start = (point_t){0, 0};
    edge_t *const edges = r->edges;
    int16_t *const change = r->change;
    const int top = r->area_top < r->top ? r->top : (int)r->area_top;
    const int bottom = r->area_bottom > r->bottom ? r->bottom : up(r->area_bottom);
    for (int y = top; y < bottom; y++) r->starts[y - r->top] = -1;
    for (int i = 0; i < r->edge_count; i++) {
        int y = (edges[i].y0 < r->top ? r->top : (int)edges[i].y0) - r->top;
        edges[i].next = r->starts[y];
        r->starts[y] = i;
    }
    int active = -1;
    for (int y = top; y < bottom; y++) {
        for (int i = r->starts[y - r->top]; i >= 0;) { // edges that begin in this row
            int next = edges[i].next;
            edges[i].next = active;
            active = i;
            i = next;
        }
        const int left = r->from[y], right = r->to[y];
        int lo = right, hi = left;
        int16_t *link = NULL;
        for (int i = active; i >= 0; i = edges[i].next) {
            const edge_t *e = &edges[i];
            const float from = e->y0 > y ? e->y0 : y, to = e->y1 < y + 1 ? e->y1 : y + 1;
            const float a = clampf(e->x + (from - e->y0) * e->slope, left, right), b = clampf(e->x + (to - e->y0) * e->slope, left, right);
            if (to > from) {
                cross_row(change, a, b, (to - from) * e->way * FULL);
                const int x0 = a < b ? a : b, x1 = a < b ? b : a;
                if (x0 < lo) lo = x0;
                if (x1 + 1 > hi) hi = x1 + 1;
            }
            if (e->y1 > y + 1) link = &edges[i].next; // else it ends in this row
            else if (link) *link = e->next;
            else active = e->next;
        }
        uint16_t *row = r->fb + y * r->stride;
        int cover = 0;
        for (int x = lo; x <= hi && lo < right;) {
            cover += change[x];
            change[x] = 0;
            int same = x + 1; // pixels with the same coverage
            while (same <= hi && change[same] == 0) same++;
            const int stop = same < right ? same : right, alpha = (abs(cover) + FULL / 64) * 32 / FULL;
            if (alpha >= 32) fill(row + x, stop - x, color);
            else if (alpha > 0) for (int i = x; i < stop; i++) row[i] = blend(row[i], color, alpha);
            x = same;
        }
        if (lo >= right) for (int x = lo; x <= hi; x++) change[x] = 0;
    }
    r->edge_count = 0;
    r->area_top = r->width, r->area_bottom = 0;
}
