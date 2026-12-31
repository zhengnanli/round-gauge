// A glass of water. It rises with the speed, and stays level while the glass turns or the car leans on it: that comes from the
// accelerometer. Above the speed limit it fills the glass and turns red. When the car is parked, somebody lives in it.
#include <stdlib.h>
#include <string.h>
#include "face.h"

// The surface is a row of columns that push the water to each other, as shallow water does.
#define CELL 8                // pixels
#define CELLS 60
#define FIRST (MID - CELL * CELLS / 2) // the left wall, a little outside the glass
#define WAVE_SPEED 776.0f     // pixels/s: it swings from side to side and back in 1.2 s
#define FRICTION 1.4f         // 1/s
#define SMOOTHING 500.0f      // pixels^2/s: short waves end sooner than long ones
#define STEP_S 0.004f
#define STEEPEST 1.0f         // 45 degrees
#define HIGHEST 230.0f

#define EMPTY_Y 340.0f        // the surface at standstill
#define FULL_Y 84.0f
#define PARKED_Y 236.0f
#define FLOODED_Y -70.0f
#define PARKED_MS 3000        // with the lever in P
#define STANDING_MS 30000     // when the car does not tell the lever

static lv_obj_t *water, *ink;
// The tables are on the heap, which is in the external memory: the internal one is for the tasks
static float *height, *flow; // of the columns: up from the level; from column i - 1 to i, 0 at the walls
static float level = EMPTY_Y, red, choppy = 2, phase;
static int16_t *front, *back; // the two surfaces, in 1/16 pixels from the top
static int front_top, front_bottom, back_top; // the highest and the lowest of them
static uint16_t (*shades)[4], line, behind, wet; // the water by rows, with the dots that hide the steps between the colors
static struct { int16_t from, to; } *inked; // the part of each row that has something written on it

// All that is written on the glass. White above the water, and dark in it.
typedef struct { char number[12], unit[8], low[20], clock[24], gear[12], limit[12]; bool over, eyes, empty; } words_t;
static words_t shown;
#define LOW_Y 384             // the line for the fuel. On a red plate when there is not much left
#define PLATE 20              // half its height
static int plate;             // half its width
static uint16_t plate_color;

// The one who lives in the water: two balls with lids, which swim, and a mouth. An iris looks around on each ball.
#define BALL 58               // radius, pixels
#define APART 63              // from the middle to the middle of a ball
#define SUB 8                 // positions are in 1/8 pixel, so that slow movements are smooth
#define ZEDS 3
#define ZED 34                // pixels
#define SHUT 0.28f            // where the lids meet, of the radius below the middle
#define SLEEPY_S 40
#define ASLEEP_S 55
typedef struct { int x, y, radius; uint32_t color; bool looks; } disc_t; // from the middle of the ball; looks: it moves with the iris
static const disc_t discs[] = {
    {0, 0, BALL, 0xAFC3E6, false}, {0, 3, BALL - 4, 0xFFFFFF, false},
    {0, 0, 35, 0x7A2E00, true}, {0, 0, 32, 0xFF8A1E, true}, {0, 7, 23, 0xFFC04A, true}, {0, 0, 22, 0x0B1024, true},
    {-10, -13, 11, 0xFFFFFF, true}, {11, 12, 5, 0xFFFFFF, true},
};
#define DISCS ((int)(sizeof discs / sizeof discs[0]))
static struct { int x, y, look_x, look_y; } balls[2]; // 1/8 pixel
static struct { int16_t top, low, part_top, part_low; } lids[2 * BALL]; // by columns: 1/16 pixels from the middle, and 256 / the length of their slope
#define MOUTH 38              // half of its width, pixels
static struct { int16_t top, low; } mouth[2 * MOUTH]; // by columns: 1/16 pixels from the top of the glass; the same where it has ended
static int mouth_top, mouth_low; // rows
static bool laughs;             // its tongue shows
static struct { int x, y, strength; } zeds[ZEDS];
static lv_obj_t *zed;
static uint16_t disc_colors[DISCS], lid_light, lid_dark, lash, tongue;

static void step(float slope, float seconds)
{
    for (float left = seconds; left > 0; left -= STEP_S) {
        float before = 0;
        for (int i = 1; i < CELLS; i++) {
            const float here = flow[i], bend = before - 2 * here + flow[i + 1];
            flow[i] += STEP_S * (slope - (height[i] - height[i - 1]) / CELL - FRICTION * here + SMOOTHING / (CELL * CELL) * bend);
            before = here;
        }
        for (int i = 0; i < CELLS; i++) height[i] -= STEP_S * WAVE_SPEED * WAVE_SPEED / CELL * (flow[i + 1] - flow[i]);
    }
    float mean = 0;
    for (int i = 0; i < CELLS; i++) mean += height[i] / CELLS;
    for (int i = 0; i < CELLS; i++) height[i] = LV_CLAMP(-HIGHEST, height[i] - mean, HIGHEST);
}

// The slope in which the surface comes to rest: across the direction that the sensor feels as up
static float rest(const gauge_data_t *d)
{
    const float r = d->felt_right, u = d->felt_up, strength = LV_CLAMP(0, (hypotf(r, u) - 0.15f) * 4, 1); // 0: the board lies flat
    return u > fabsf(r) / STEEPEST ? -r / u * strength : (r > 0 ? -STEEPEST : STEEPEST) * strength;
}

static void find_surfaces(void)
{
    int16_t edge[2][CELLS];
    for (int i = 0; i < CELLS; i++) {
        const float k = (i + 0.5f) * CELL - CELL * CELLS / 2, long_wave = k * 0.016f, short_wave = k * 0.031f;
        edge[0][i] = 16 * (level - height[i] + choppy * (sinf(long_wave + phase) + 0.45f * sinf(short_wave - phase * 1.7f)));
        edge[1][i] = 16 * (level - 11 - 0.75f * height[i] + choppy * (sinf(long_wave - phase * 0.8f + 2) + 0.45f * sinf(short_wave - phase * 1.7f)));
    }
    front_top = back_top = INT16_MAX, front_bottom = INT16_MIN;
    for (int x = 0; x < SIZE; x++) {
        const int at = x - FIRST - CELL / 2, i = at / CELL, part = at % CELL;
        front[x] = (edge[0][i] * (CELL - part) + edge[0][i + 1] * part) / CELL;
        back[x] = (edge[1][i] * (CELL - part) + edge[1][i + 1] * part) / CELL;
        front_top = LV_MIN(front_top, front[x]), front_bottom = LV_MAX(front_bottom, front[x]), back_top = LV_MIN(back_top, back[x]);
    }
}

static uint16_t color_of(uint32_t blue, uint32_t alarm) { return lv_color_to_u16(lv_color_mix(HEX(alarm), HEX(blue), lroundf(red * 255))); }

static void find_colors(void)
{
    static const uint8_t dots[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    static const uint8_t ends[2][2][3] = {{{0x63, 0xA4, 0xFF}, {0x24, 0x50, 0xD8}}, {{0xF4, 0x3A, 0x3E}, {0x9A, 0x08, 0x18}}}; // blue, red: top, bottom
    for (int y = 0; y < SIZE; y++) {
        const float t = LV_CLAMP(0, (y - 60) / (SIZE - 60.0f), 1);
        float c[3];
        for (int i = 0; i < 3; i++) {
            const float blue = ends[0][0][i] + t * (ends[0][1][i] - ends[0][0][i]), alarm = ends[1][0][i] + t * (ends[1][1][i] - ends[1][0][i]);
            c[i] = (blue + red * (alarm - blue)) / 255;
        }
        for (int x = 0; x < 4; x++) {
            const float dot = dots[y % 4][x] / 16.0f;
            shades[y][x] = (int)(c[0] * 31 + dot) << 11 | (int)(c[1] * 63 + dot) << 5 | (int)(c[2] * 31 + dot);
        }
    }
    line = color_of(0xD8EAFF, 0xFFD0CA), behind = color_of(0x24407E, 0x6E1420), wet = color_of(0x07163F, 0xFFFFFF);
}

static inline uint16_t mix(uint16_t over, uint16_t under, int part) // of 255
{
    const uint32_t mask = 0x07E0F81F, a = (over | (uint32_t)over << 16) & mask, b = (under | (uint32_t)under << 16) & mask; // room beside each color
    const uint32_t c = (b + ((a - b) * ((part + 4) >> 3) >> 5)) & mask;
    return c | c >> 16;
}
static inline int cover(int depth) { return depth <= 0 ? 0 : depth >= 16 ? 255 : depth * 16; } // of a pixel, from its depth below an edge

// One row of one eye
static void paint_ball(uint16_t *out, int y, int left, int right, int ball)
{
    const int cx = balls[ball].x, cy = balls[ball].y, first = cx / SUB - BALL, down = y * SUB + SUB / 2 - cy;
    if (abs(down) >= BALL * SUB) return;
    uint16_t row[2 * BALL];
    uint8_t solid[2 * BALL];
    for (int k = 0; k < DISCS; k++) {
        const disc_t *d = &discs[k];
        const int r = d->radius * SUB, x = cx + d->x * SUB + (d->looks ? balls[ball].look_x : 0), v = down - d->y * SUB - (d->looks ? balls[ball].look_y : 0);
        if (abs(v) > r + SUB) {
            if (k == 0) return;
            continue;
        }
        // Half of its width in this row, up to where it is whole and up to where it ends: only the pixels between them are mixed
        const int whole = r * r - v * v - 8 * r, ends = whole + 16 * r, wide = ends > 0 ? sqrtf(ends) : 0, full = whole > 0 ? sqrtf(whole) : -1;
        const int from = LV_MAX(0, (x - wide) / SUB - first), to = LV_MIN(2 * BALL, (x + wide) / SUB + 1 - first);
        if (k == 0) memset(solid, 0, sizeof solid);
        for (int i = from; i < to; i++) {
            const int h = (first + i) * SUB + SUB / 2 - x;
            if (abs(h) <= full) {
                if (k == 0) solid[i] = 255;
                row[i] = disc_colors[k];
                continue;
            }
            const int part = 128 + (r * r - h * h - v * v) * 16 / r; // near the edge: 128 + 256 * the pixels inside
            if (part <= 0) continue;
            if (k == 0) row[i] = disc_colors[0], solid[i] = LV_MIN(part, 255);
            else row[i] = part >= 255 ? disc_colors[k] : mix(disc_colors[k], row[i], part);
        }
    }
    const int middle = down * 16 / SUB, below = y * 16 + 16;
    const uint16_t skin = mix(lid_dark, lid_light, LV_CLAMP(0, (down + BALL * SUB) * 255 / (BALL * SUB * 5 / 4), 255));
    for (int i = LV_MAX(0, left - first), end = LV_MIN(2 * BALL, right - first); i < end; i++) {
        if (!solid[i]) continue;
        const int x = first + i, over = (lids[i].top - middle) * lids[i].part_top >> 8, under = (middle - lids[i].low) * lids[i].part_low >> 8;
        uint16_t c = over >= 16 || under >= 16 ? skin : row[i];
        if (over > 0 && over < 16) c = mix(skin, c, cover(over));
        if (under > 0 && under < 16) c = mix(skin, c, cover(under));
        if (over > -44 && over < 36) c = mix(lash, c, cover(LV_MIN(over + 44, 36 - over)));
        if (under > -28 && under < 28) c = mix(lash, c, cover(28 - abs(under)));
        const int depth = below - 24 - front[x];
        if (depth > 0) c = mix(shades[y][x & 3], c, depth >= 16 ? 120 : depth * 120 / 16); // the water before it
        if (depth + 48 > 0 && depth < 16) c = mix(line, c, cover(depth + 48) * (16 - LV_MAX(depth, 0)) / 32);
        out[x] = solid[i] == 255 ? c : mix(c, out[x], solid[i]);
    }
}

static void paint_mouth(uint16_t *out, int y, int left, int right)
{
    if (y < mouth_top || y >= mouth_low) return;
    const int middle = y * 16 + 8, first = MID - MOUTH;
    for (int i = LV_MAX(0, left - first), end = LV_MIN(2 * MOUTH, right - first); i < end; i++) {
        const int inside = LV_MIN(middle - mouth[i].top, mouth[i].low - middle) + 8;
        if (inside <= 0 || mouth[i].low <= mouth[i].top) continue;
        const int x = i - MOUTH, hill = mouth_low * 16 - 14 * 16 + x * x / 2; // the tongue
        const uint16_t c = laughs && middle > hill && mouth[i].low - middle > 40 ? tongue : lash;
        out[first + i] = mix(c, out[first + i], cover(inside));
    }
}

static void paint_zeds(uint16_t *out, int y, int left, int right)
{
    const lv_draw_buf_t *const b = lv_canvas_get_draw_buf(zed);
    for (int k = 0; k < ZEDS; k++) {
        const int row = y - zeds[k].y;
        if (!zeds[k].strength || row < 0 || row >= ZED) continue;
        const uint8_t *const letter = b->data + row * b->header.stride;
        for (int i = LV_MAX(0, left - zeds[k].x), end = LV_MIN(ZED, right - zeds[k].x); i < end; i++)
            if (letter[i]) out[zeds[k].x + i] = mix(line, out[zeds[k].x + i], letter[i] * zeds[k].strength / 255);
    }
}

static void paint(uint16_t *pixels, int stride, int left, int right, int top, int bottom)
{
    const uint8_t *const letters = lv_canvas_get_draw_buf(ink)->data;
    const int letters_stride = lv_canvas_get_draw_buf(ink)->header.stride;
    for (int y = top; y < bottom; y++) {
        uint16_t *const out = pixels + y * stride;
        const uint16_t *const shade = shades[y];
        const int below = y * 16 + 16; // the lower end of this row. The bright line is 3 pixels thick
        if (below - 24 - 16 >= front_bottom) {
            for (int x = left; x < right; x++) out[x] = shade[x & 3];
        } else if (below <= back_top && below + 24 <= front_top) {
            memset(out + left, 0, (right - left) * 2);
        } else {
            for (int x = left; x < right; x++) {
                const int depth = below - 24 - front[x];
                if (depth >= 16) { out[x] = shade[x & 3]; continue; }
                const int far = cover(below - back[x]);
                uint16_t c = far == 255 ? behind : far ? mix(behind, 0, far) : 0;
                if (depth + 48 > 0) c = mix(line, c, cover(depth + 48));
                out[x] = depth > 0 ? mix(shade[x & 3], c, cover(depth)) : c;
            }
        }
        const bool on_plate = shown.empty && abs(y - LOW_Y) < PLATE;
        for (int x = LV_MAX(left, MID - plate), end = on_plate ? LV_MIN(right, MID + plate) : 0; x < end; x++) {
            const int h = LV_MAX(0, abs(2 * (x - MID) + 1) - 2 * (plate - PLATE)), v = 2 * (y - LOW_Y) + 1; // half pixels, from the middle of its round end
            const int part = 128 + (4 * PLATE * PLATE - h * h - v * v) * 32 / PLATE;
            if (part > 0) out[x] = part >= 255 ? plate_color : mix(plate_color, out[x], part);
        }
        const uint8_t *const letter = letters + y * letters_stride;
        for (int x = LV_MAX(left, inked[y].from), end = LV_MIN(right, inked[y].to); x < end; x++) {
            if (!letter[x]) continue;
            const int depth = on_plate ? 0 : cover(below - 8 - front[x]);
            const uint16_t c = depth == 0 ? 0xFFFF : depth == 255 ? wet : mix(wet, 0xFFFF, depth);
            out[x] = letter[x] == 255 ? c : mix(c, out[x], letter[x]);
        }
        if (shown.eyes) paint_ball(out, y, left, right, 0), paint_ball(out, y, left, right, 1), paint_mouth(out, y, left, right), paint_zeds(out, y, left, right);
    }
}

static void print(lv_layer_t *layer, const char *s, const lv_font_t *font, int cx, int cy, lv_color_t color)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s, d.font = font, d.color = color, d.align = LV_TEXT_ALIGN_CENTER;
    const int h = lv_font_get_line_height(font);
    const lv_area_t a = {cx - 200, cy - h / 2, cx + 200, cy - h / 2 + h};
    lv_draw_label(layer, &d, &a);
}

static void box(lv_layer_t *layer, int cx, int cy, int w, int h, int radius)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_white(), d.bg_opa = LV_OPA_COVER, d.radius = radius;
    const lv_area_t a = {cx - w / 2, cy - h / 2, cx - w / 2 + w - 1, cy - h / 2 + h - 1};
    lv_draw_rect(layer, &d, &a);
}

static void write_words(const words_t *w)
{
    if (!memcmp(w, &shown, sizeof shown)) return;
    shown = *w;
    lv_canvas_fill_bg(ink, lv_color_black(), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(ink, &layer);
    const lv_color_t white = lv_color_white();
    if (!w->eyes) {
        print(&layer, w->number, &inter_136, MID, 222, white);
        print(&layer, w->unit, &inter_17, MID, 318, white);
        print(&layer, w->gear, &race_32, 122, 92, white);
        if (w->limit[0]) box(&layer, 345, 93, 52, 50, 12), print(&layer, w->limit, &race_20, 344, 93, lv_color_black());
    }
    print(&layer, w->clock, &race_20, MID, 48, white);
    print(&layer, w->low, w->over ? &race_32 : &race_20, MID, LOW_Y, white);
    lv_point_t size;
    lv_text_get_size(&size, w->low, &race_20, 0, 0, SIZE, LV_TEXT_FLAG_NONE);
    plate = size.x / 2 + 18;
    lv_canvas_finish_layer(ink, &layer);
    const lv_draw_buf_t *b = lv_canvas_get_draw_buf(ink);
    for (int y = 0; y < SIZE; y++) {
        const uint8_t *row = b->data + y * b->header.stride;
        int from = 0, to = SIZE;
        while (from < SIZE && !row[from]) from++;
        while (to > from && !row[to - 1]) to--;
        inked[y].from = from, inked[y].to = to;
    }
}

static bool is_parked(const gauge_data_t *d)
{
    static uint32_t since;
    static bool stood;
    const bool stands = d->link == LINK_LIVE && d->v[CH_SPEED] == 0 && (d->lever == 0 || d->lever == 'P');
    if (!stands || !stood) since = lv_tick_get();
    stood = stands;
    return stands && lv_tick_elaps(since) >= (d->lever ? PARKED_MS : STANDING_MS);
}

static float toward(float from, float to, float part) { return from + (to - from) * LV_MIN(1, part); }

// The edge of a lid on a ball is a part of an ellipse. -1: its upper rim, 1: the lower one. A cheek is round the other way, and pushes the
// lower lid up in the middle: that is what makes eyes smile
static void place_lids(float top, float low, float cheek)
{
    for (int i = 0; i < 2 * BALL; i++) {
        const float x = i + 0.5f - BALL, s = sqrtf(BALL * BALL - x * x), hill = cheek * BALL + x * x / 88;
        const bool pushed = hill < low * s;
        lids[i].top = 16 * top * s, lids[i].low = 16 * (pushed ? hill : low * s);
        lids[i].part_top = 256 / hypotf(1, top * x / s), lids[i].part_low = 256 / hypotf(1, pushed ? x / 44 : low * x / s);
    }
}

// Between two curves that meet at its corners. wide: half its width; top and low: how far they hang in the middle, pixels
static void place_mouth(float x_look, float wide, float top, float low)
{
    const float cy = (balls[0].y + balls[1].y) / 2.0f / SUB + 76, slope = (balls[1].y - balls[0].y) / (float)SUB / (2 * APART);
    mouth_top = SIZE, mouth_low = 0;
    for (int i = 0; i < 2 * MOUTH; i++) {
        const float x = i + 0.5f - MOUTH - x_look, k = 1 - x * x / (wide * wide), y = cy + slope * x;
        mouth[i].top = mouth[i].low = 0;
        if (k <= 0) continue;
        mouth[i].top = 16 * (y + top * k), mouth[i].low = 16 * (y + low * sqrtf(k) * (0.35f + 0.65f * sqrtf(k)));
        mouth_top = LV_MIN(mouth_top, mouth[i].top / 16 - 1), mouth_low = LV_MAX(mouth_low, mouth[i].low / 16 + 2);
    }
}

// It looks around and at the lower side of a turned glass, blinks and smiles. After a while without a bump it falls asleep. A door that
// closes, or a hand on the glass, wakes it.
static void live(const gauge_data_t *d, float jolt, bool arrives, float seconds)
{
    static const int8_t looks[][2] = {{0, 2}, {-19, 2}, {-4, 0}, {18, -3}, {3, 3}, {11, 10}, {-13, -9}};
    static float x, y, top, low, cheek = 1, calm, usual, next_look, next_blink, next_smile, wide, clock, lips[3] = {32, 12, 22};
    static unsigned look;
    if (arrives) calm = 0, usual = d->felt_right, next_blink = 3.5f, next_smile = 0.8f, wide = 0, top = low = SHUT, cheek = 1; // it opens its eyes, and is glad to see you
    calm += seconds, clock += seconds;
    if (fabsf(jolt) > 0.04f || fabsf(d->felt_right - usual) > 0.12f) {
        if (calm > SLEEPY_S) wide = 1.6f;
        calm = LV_MIN(calm, 1), usual = d->felt_right;
    }
    const bool asleep = calm > ASLEEP_S, sleepy = calm > SLEEPY_S;
    if ((next_look -= seconds) < 0) look = (look + 1) % (sizeof looks / sizeof looks[0]), next_look = 1.2f + lv_rand(0, 2600) / 1000.0f;
    if ((next_blink -= seconds) < -0.13f) next_blink = 1.8f + lv_rand(0, 3600) / 1000.0f;
    if ((next_smile -= seconds) < -2.2f) next_smile = 5 + lv_rand(0, 6000) / 1000.0f;
    wide = LV_MAX(0, wide - seconds);
    const bool smiles = next_smile < 0 && !sleepy && !wide, blinks = next_blink < 0 && !smiles && !wide;

    const float turned = LV_CLAMP(-20, -40 * d->felt_right, 20);
    x = toward(x, asleep || wide || smiles ? 0 : LV_CLAMP(-21, looks[look][0] + turned, 21), seconds * 11);
    y = toward(y, asleep ? 8 : smiles ? -13 : wide ? 0 : looks[look][1] + (sleepy ? 6 : 0), seconds * 11);
    top = toward(top, asleep || blinks ? SHUT : sleepy ? -0.1f : smiles || wide ? -1.1f : -0.84f, seconds * (blinks ? 34 : asleep || sleepy ? 3 : 16));
    low = toward(low, asleep || blinks ? SHUT : 1.1f, seconds * (blinks ? 34 : 14));
    cheek = toward(cheek, smiles ? -0.12f : 1.1f, seconds * 14);
    place_lids(top, low, cheek);

    for (int i = 0; i < 2; i++) {
        const int cx = MID + (i ? APART : -APART);
        const float up = 20 + (smiles ? 7 + 3 * sinf(clock * 12) : wide ? 12 : asleep ? 3 * sinf(clock * 1.6f) + 3 : 0);
        const float cy = LV_CLAMP(110, PARKED_Y - up - 0.8f * height[(cx - FIRST) / CELL], 340);
        balls[i].x = cx * SUB, balls[i].y = arrives ? lroundf(cy * SUB) : lroundf(toward(balls[i].y, cy * SUB, seconds * 12));
        balls[i].look_x = lroundf(x * SUB), balls[i].look_y = lroundf(y * SUB);
    }
    const float shapes[][3] = {{32, 12, 22}, {37, 2, 34}, {11, -12, 12}, {17, 6, 13}}; // smiles, laughs, says "oh", sleeps
    const float *const shape = shapes[smiles ? 1 : wide ? 2 : asleep ? 3 : 0];
    for (int k = 0; k < 3; k++) lips[k] = toward(lips[k], shape[k], seconds * 12);
    laughs = lips[2] - lips[1] > 20 && !wide;
    place_mouth(x * 0.25f, lips[0], lips[1], lips[2]);
    for (int k = 0; k < ZEDS; k++) { // they rise beside the right eye, one after the other
        const float t = fmodf(clock / 4.2f + k / (float)ZEDS, 1);
        zeds[k].x = MID + 104 + lroundf(26 * t + 7 * sinf(t * 9 + k)), zeds[k].y = 176 - lroundf(108 * t);
        zeds[k].strength = asleep && calm > ASLEEP_S + 1.5f ? lroundf(255 * LV_MIN(1, 4 * LV_MIN(t, 1 - t))) : 0;
    }
}

static void create(lv_obj_t *scr)
{
    ink = lv_canvas_create(scr);
    lv_draw_buf_t *b = lv_draw_buf_create(SIZE, SIZE, LV_COLOR_FORMAT_L8, 0);
    height = calloc(CELLS, sizeof *height), flow = calloc(CELLS + 1, sizeof *flow), front = calloc(SIZE, sizeof *front), back = calloc(SIZE, sizeof *back);
    shades = calloc(SIZE, sizeof *shades), inked = calloc(SIZE, sizeof *inked);
    if (!b || !height || !flow || !front || !back || !shades || !inked) abort();
    lv_canvas_set_draw_buf(ink, b);
    lv_obj_add_flag(ink, LV_OBJ_FLAG_HIDDEN);
    zed = lv_canvas_create(scr);
    b = lv_draw_buf_create(ZED, ZED, LV_COLOR_FORMAT_L8, 0);
    if (!b) abort();
    lv_canvas_set_draw_buf(zed, b);
    lv_canvas_fill_bg(zed, lv_color_black(), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(zed, &layer);
    print(&layer, "Z", &race_32, ZED / 2, ZED / 2, lv_color_white());
    lv_canvas_finish_layer(zed, &layer);
    lv_obj_add_flag(zed, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < DISCS; k++) disc_colors[k] = lv_color_to_u16(HEX(discs[k].color));
    lid_light = lv_color_to_u16(HEX(0x8C9BFF)), lid_dark = lv_color_to_u16(HEX(0x3A48B8)), lash = lv_color_to_u16(HEX(0x10163E)), tongue = lv_color_to_u16(HEX(0xFF6B7F));
    plate_color = lv_color_to_u16(HEX(0xE0182D));
    water = ui_pixels(scr, paint);
    find_colors();
}

static void update(const gauge_data_t *d)
{
    static uint32_t before;
    static float felt_up, forward;
    const float seconds = LV_CLAMP(33, lv_tick_elaps(before), 100) / 1000.0f;
    const bool long_ago = lv_tick_elaps(before) > 1000; // another face was on the glass
    before = lv_tick_get();
    const float v = isnan(d->v[CH_SPEED]) ? 0 : d->v[CH_SPEED];
    const int over = ui_over(d);
    const bool parked = is_parked(d);

    // Bumps, the pedals: the water jumps in the middle
    const float jolt = long_ago ? 0 : d->felt_up - felt_up + 0.6f * (d->g_forward - forward);
    felt_up = d->felt_up, forward = d->g_forward;
    for (int i = 1; i < CELLS; i++) flow[i] += 0.13f * LV_CLAMP(-0.5f, jolt, 0.5f) * sinf(2 * (float)M_PI * i / CELLS);
    step(rest(d), seconds);
    choppy += (LV_CLAMP(2, 2 + v * 0.02f + 40 * fabsf(jolt), 9) - choppy) * LV_MIN(1, seconds * 3);
    phase += seconds * 2.7f;
    if (phase > 20 * (float)M_PI) phase -= 20 * (float)M_PI; // whole turns of all waves
    level += ((over ? FLOODED_Y : parked ? PARKED_Y : LV_CLAMP(FULL_Y, EMPTY_Y - 1.6f * v, EMPTY_Y)) - level) * LV_MIN(1, seconds * 4);
    const float alarm = over ? LV_MIN(1, red + seconds * 4) : LV_MAX(0, red - seconds * 2);
    if (alarm != red) red = alarm, find_colors();
    find_surfaces();

    words_t w;
    memset(&w, 0, sizeof w); // it is compared by its bytes
    if (isnan(d->v[CH_SPEED])) strcpy(w.number, "--");
    else snprintf(w.number, sizeof w.number, "%.0f", ui_value(d, CH_SPEED));
    strcpy(w.unit, ui_unit(CH_SPEED));
    w.over = over;
    if (over) snprintf(w.low, sizeof w.low, "+%d over", over);
    else if (!isnan(d->v[CH_FUEL])) snprintf(w.low, sizeof w.low, "Fuel %.0f%%", d->v[CH_FUEL]), w.empty = d->v[CH_FUEL] < FUEL_LOW;
    if (d->hour >= 0) snprintf(w.clock, sizeof w.clock, "%d:%02d", d->hour, d->minute);
    const bool drives = !d->lever || d->lever == 'D';
    if (d->lever) w.gear[0] = d->lever;
    if (drives && d->v[CH_GEAR] > 0) snprintf(w.gear, sizeof w.gear, "%.0f", d->v[CH_GEAR]);
    if (d->limit) snprintf(w.limit, sizeof w.limit, "%d", ui_limit(d->limit));
    w.eyes = parked;
    if (parked) live(d, jolt, !shown.eyes || long_ago, seconds);
    write_words(&w);
    ui_pixels_changed(water, paint);
}

const face_t face_liquid = {BIT_OF(CH_SPEED) | BIT_OF(CH_FUEL) | BIT_OF(CH_GEAR) | BIT_OF(CH_LEVER), false, create, update, {ART_NONE}};
