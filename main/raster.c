#include "raster.h"
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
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
    int16_t starts[RASTER_ROWS], change[N + 2]; // change: of the coverage, from one pixel to the next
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

static inline void fill(uint16_t *p, int n, uint16_t color)
{
    if (n > 0 && ((uintptr_t)p & 2)) *p++ = color, n--;
    const uint32_t two = color | (uint32_t)color << 16;
    for (; n >= 2; n -= 2, p += 2) *(uint32_t *)p = two;
    if (n > 0) *p = color;
}

raster_t *raster_new(void)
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
    return r;
}

void raster_reach(int top, int bottom, int *left, int *right)
{
    int y = clampi(N / 2, top, bottom - 1); // the widest of these rows
    *left = row_from[y], *right = row_to[y];
}

void raster_begin(raster_t *r, uint16_t *pixels, int top, int bottom, uint16_t background)
{
    r->fb = pixels, r->top = top, r->bottom = bottom;
    for (int y = top; y < bottom; y++) fill(pixels + y * N + row_from[y], row_to[y] - row_from[y], background);
    r->edge_count = 0;
    r->area_top = N, r->area_bottom = 0;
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
    if ((a.x < b.x ? b.x : a.x) < -outer || (a.x < b.x ? a.x : b.x) > N + outer) return;
    const int top = y0 > ra->top ? (int)y0 : ra->top, bottom = y1 < ra->bottom ? up(y1) : ra->bottom;
    const float dx = b.x - a.x, dy = b.y - a.y, length2 = dx * dx + dy * dy;
    const float scale = length2 > 0 ? 1 / sqrtf(length2) : 0, half = 0.5f / r;
    const point_t across = {-dy * scale, dx * scale};
    capsule_t out, in;
    capsule(&out, a, b, across, outer);
    if (inner > 0) capsule(&in, a, b, across, inner);
    for (int y = top; y < bottom; y++) {
        const float cy = y + 0.5f, py = cy - a.y;
        const int left = row_from[y], right = row_to[y];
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
        uint16_t *row = ra->fb + y * N;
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

void raster_ring(raster_t *ra, float outer, float inner, float part, uint16_t color, uint16_t track)
{
    const float middle = N / 2, angle = part * 2 * (float)M_PI, ex = sinf(angle), ey = -cosf(angle);
    const float by_outer = 0.5f / outer, by_inner = 0.5f / inner;
    const float width = outer - inner, half = (outer + inner) / 2;
    for (int y = ra->top; y < ra->bottom; y++) {
        const float dy = y + 0.5f - middle, in2 = (inner - 1) * (inner - 1) - dy * dy, out2 = (outer + 1) * (outer + 1) - dy * dy;
        if (out2 <= 0) continue;
        const int in = in2 > 0 ? (int)sqrtf(in2) : 0, out = sqrtf(out2) + 1;
        uint16_t *row = ra->fb + y * N;
        // Pixels between these are inside the ring for sure
        const float in3 = (inner + 1) * (inner + 1) - dy * dy, out3 = (outer - 1) * (outer - 1) - dy * dy;
        const int full_in = in3 > 0 ? (int)sqrtf(in3) + 1 : 0, full_out = out3 > 0 ? (int)sqrtf(out3) : 0;
        for (int side = 0; side < 2; side++) {
            const int from = clampi(side ? N / 2 + in : N / 2 - out, row_from[y], row_to[y]), to = clampi(side ? N / 2 + out : N / 2 - in, row_from[y], row_to[y]);
            const int solid = side ? N / 2 + full_in : N / 2 - full_out, solid_end = side ? N / 2 + full_out : N / 2 - full_in;
            #define DONE(x) (part > 0 && (part <= 0.5f ? side && ex * dy - ey * ((x) + 0.5f - middle) <= 0 : side || ex * dy - ey * ((x) + 0.5f - middle) <= 0))
            const bool one = DONE(from) == DONE(to - 1); // the end of the colored part is not in this row
            const uint16_t color1 = DONE(from) ? color : track;
            for (int x = from; x < to; x++) {
                if (x == solid && one && solid < solid_end) {
                    fill(row + x, solid_end - x, color1);
                    x = solid_end - 1;
                    continue;
                }
                const float dx = x + 0.5f - middle, d2 = dx * dx + dy * dy;
                const float a = outer + 0.5f - (d2 + outer * outer) * by_outer, b = (d2 + inner * inner) * by_inner - inner + 0.5f;
                const float alpha = a < b ? a : b;
                if (alpha <= 0) continue;
                const uint16_t c = one ? color1 : DONE(x) ? color : track;
                row[x] = alpha >= 1 ? c : blend(row[x], c, (uint32_t)(alpha * 32));
            }
        }
    }
    if (part <= 0) return;
    raster_line(ra, (point_t){middle, middle - half}, (point_t){middle, middle - half}, width, color); // round ends
    const point_t end = {middle + ex * half, middle + ey * half};
    raster_line(ra, end, end, width, color);
}

void raster_sign(raster_t *ra, point_t p, const uint8_t *alpha, int size, uint16_t color)
{
    const float left = p.x - size / 2.0f, top = p.y - size / 2.0f;
    const int x0 = floorf(left), y0 = floorf(top);
    const uint32_t fx = (left - x0) * 16, fy = (top - y0) * 16; // the sign lies between the pixels
    for (int y = clampi(y0, ra->top, ra->bottom); y < clampi(y0 + size + 1, ra->top, ra->bottom); y++)
        for (int x = clampi(x0, row_from[y], row_to[y]); x < clampi(x0 + size + 1, row_from[y], row_to[y]); x++) {
            const int i = x - x0, j = y - y0;
            #define AT(i, j) ((i) >= 0 && (i) < size && (j) >= 0 && (j) < size ? alpha[(j) * size + (i)] : 0u)
            const uint32_t a = (AT(i, j) * (16 - fx) + AT(i - 1, j) * fx) * (16 - fy) + (AT(i, j - 1) * (16 - fx) + AT(i - 1, j - 1) * fx) * fy;
            uint16_t *to = ra->fb + y * N + x;
            if (a) *to = blend(*to, color, (a + 1024) >> 11);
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
        const int left = row_from[y], right = row_to[y];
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
        uint16_t *row = r->fb + y * N;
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
    r->area_top = N, r->area_bottom = 0;
}
