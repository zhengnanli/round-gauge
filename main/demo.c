// The demo: one car drives a route in San Francisco, and all faces show it. It pulls away hard, brakes, and stops at each corner and at the goal.
#include "demo.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "phone_link.h"

#define COUNT_S 10 // to get the camera ready
#define FACE_MS 4200
#define SPRINT_MS 9000
#define FIRST_MAP_MS 40000 // of each drive. The other faces take 85 s, and then the map shows the rest up to the goal
#define THEME_MS 10000 // each theme of the map
#define CORNER_S 1.5f
#define GOAL_S 8           // for the banner
#define ARRIVED_M 25       // as in Route.java of the phone app
#define TOP 31.0f          // m/s
#define PULL 6.0f          // m/s^2, when it starts
#define BRAKE 6.0f
#define POINTS 240
#define MM_PER_PIXEL 800 // closer than usual. With a phone, it says how close
#define GOAL "The Marina"
#define LIMIT 80 // km/h, 50 mph

static const char route_text[] = {
#embed "../sim/demo/san_francisco.txt"
    , 0};
static const uint8_t arrow_right[] = {
#embed "assets/right.a4"
};
static const uint8_t arrow_ahead[] = {
#embed "assets/ahead.a4"
};

// On the heap, which is in the external memory: the internal one is for the tasks. x, y: units of the map; at: meters from the start;
// bend: angle over length, to the right; fastest: m/s, 0 to stop
static struct { double x, y; float at, bend, fastest; char turn; char street[32]; } *points;
static int count;
static uint32_t begun, before, face_since, lap_since, theme_since, sent;
static int face;
static bool arrived;
static int counting; // seconds until the drive begins
static char arrow; // that the map has
static float at, speed, pull, waits; // the car: meters, m/s, m/s^2, seconds that it still stands
static int leg;                      // it is between this point and the next
static float shown[CH_COUNT], forward, right;
static sprint_t sprint;
static bool sprint_us;

#define WORLD (1 << 26)
static float meters_per_unit;

// The heading from a point to the next, clockwise from the north
static float way(int i) { return atan2(points[i + 1].x - points[i].x, points[i].y - points[i + 1].y); }

static bool read_points(void)
{
    if (points) return true;
    points = calloc(POINTS, sizeof *points);
    if (!points) return false;
    for (const char *l = route_text; l && *l && count < POINTS; l = strchr(l, '\n'), l = l ? l + 1 : l) {
        double latitude, longitude;
        char turn = 0, street[32] = "";
        if (*l == '#' || sscanf(l, "%lf %lf %*f%*[ ]%c %31[^\n]", &latitude, &longitude, &turn, street) < 2) continue;
        const double a = latitude * M_PI / 180;
        points[count].x = (longitude + 180) / 360 * WORLD, points[count].y = (1 - asinh(tan(a)) / M_PI) / 2 * WORLD;
        points[count].turn = street[0] ? turn : 0;
        strcpy(points[count++].street, street);
        meters_per_unit = cos(a) * 40075016.7 / WORLD;
    }
    for (int i = 1; i < count; i++) points[i].at = points[i - 1].at + hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y) * meters_per_unit;
    for (int i = 1; i + 1 < count; i++) {
        const float turned = remainderf(way(i) - way(i - 1), 2 * (float)M_PI);
        points[i].bend = turned / ((points[i + 1].at - points[i - 1].at) / 2);
        points[i].fastest = points[i].turn ? 0 : fminf(TOP, fmaxf(5, sqrtf(5 / (fabsf(points[i].bend) + 1e-4f))));
    }
    return true;
}

static uint8_t *put(uint8_t *p, uint32_t v, int bytes)
{
    for (; bytes--; v >>= 8) *p++ = v;
    return p;
}

static uint8_t *put_step(uint8_t *p, int v)
{
    uint32_t z = (uint32_t)v << 1 ^ (uint32_t)(v >> 31);
    for (; z > 127; z >>= 7) *p++ = z | 128;
    *p++ = z;
    return p;
}

static void send_route(void)
{
    uint8_t *const out = malloc(8 + 10 * POINTS);
    if (!out) return;
    uint8_t *p = put(put(out, points[0].x, 4), points[0].y, 4);
    for (int i = 1; i < count; i++) p = put_step(put_step(p, (int)points[i].x - (int)points[i - 1].x), (int)points[i].y - (int)points[i - 1].y);
    phone_link_inject(MAP_ROUTE, out, p - out);
    free(out);
    phone_link_inject(MAP_LIMIT, (const uint8_t[]){LIMIT}, 1);
    phone_link_inject(MAP_LANES, (const uint8_t[]){0}, 0);
}

static void send_arrow(char turn)
{
    uint8_t *const left = malloc(sizeof arrow_right);
    if (!left) return;
    arrow = turn;
    for (size_t i = 0; i < sizeof arrow_right; i++) { // the other one in a mirror, two pixels in a byte
        const uint8_t two = arrow_right[(i | 31) - (i & 31)];
        left[i] = two >> 4 | two << 4;
    }
    phone_link_inject(MAP_ARROW, turn == 'S' ? arrow_ahead : turn == 'L' ? left : arrow_right, sizeof arrow_right);
    free(left);
}

static void begin_lap(uint32_t now)
{
    at = speed = pull = 0, waits = CORNER_S;
    leg = 0, arrow = 0, arrived = false;
    lap_since = now;
    send_route();
}

static void step(float s)
{
    pull = 0;
    if (waits > 0) {
        waits -= s;
        return;
    }
    float most = TOP;
    int stop = count - 1;
    for (int i = leg + 1; i < count && points[i].at < at + 100; i++) {
        const float v = i == count - 1 ? 0 : points[i].fastest;
        most = fminf(most, sqrtf(v * v + 2 * BRAKE * fmaxf(0, points[i].at - at)));
        if (v == 0 && i < stop) stop = i;
    }
    if (most < 0.5f) most = 0.5f; // it has to get there
    pull = fmaxf(-1.5f * BRAKE, fminf(PULL * (1 - speed / 45), (most - speed) / s));
    speed += pull * s, at += speed * s;
    if (at >= points[stop].at - 0.2f) at = points[stop].at, speed = 0, waits = stop == count - 1 ? GOAL_S : CORNER_S;
    while (leg + 2 < count && points[leg + 1].at <= at) leg++;
}

// Tells the map where the car is
static void drive(void)
{
    const float t = (at - points[leg].at) / fmaxf(0.1f, points[leg + 1].at - points[leg].at), left = points[count - 1].at - at;
    const float heading = fmodf(way(leg) * 180 / (float)M_PI + 360, 360);
    uint8_t out[96], *p = put(put(out, (points[leg].x + t * (points[leg + 1].x - points[leg].x)) * 16, 4), (points[leg].y + t * (points[leg + 1].y - points[leg].y)) * 16, 4);
    p = put(put(put(p, heading * 100, 2), speed * 100, 2), meters_per_unit * 10000, 2);
    *p++ = 1; // the gauge does not remember this place
    phone_link_inject(MAP_POSITION, out, p - out);
    if (!phone_link_connected()) phone_link_inject(MAP_ZOOM, (const uint8_t[]){MM_PER_PIXEL & 255, MM_PER_PIXEL >> 8}, 2);
    const char *road = "Lombard Street";
    for (int i = 1; i <= leg; i++) if (points[i].turn) road = points[i].street;
    phone_link_inject(MAP_ROAD, (const uint8_t *)road, strlen(road) + 1);
    if (arrived) return;
    if (left < ARRIVED_M) {
        arrived = true;
        phone_link_inject(MAP_TURN, NULL, 0);
        phone_link_inject(MAP_ROUTE, NULL, 0);
        gauge_ui_note(NOTE_ARRIVED, "MISSION PASSED", GOAL); // as the phone does it
        return;
    }
    int next = leg + 1;
    while (next < count - 1 && !points[next].turn) next++;
    const float to_turn = points[next].at - at;
    const char turn = points[next].turn ? points[next].turn : 'S';
    const bool us = gauge_ui_us();
    char *text = (char *)out + 2, *const end = (char *)out + sizeof out;
    put(out, to_turn, 2);
    // Rounded as in Route.java of the phone app
    if (us && to_turn < 0.19f * 1609.344f) text += snprintf(text, end - text, "%d ft", (int)(to_turn / 0.3048f / 50 + 0.5f) * 50) + 1;
    else if (us) text += snprintf(text, end - text, "%.1f mi", to_turn / 1609.344f) + 1;
    else if (to_turn < 1000) text += snprintf(text, end - text, "%d m", to_turn < 100 ? (int)(to_turn / 10 + 0.5f) * 10 : (int)(to_turn / 50 + 0.5f) * 50) + 1;
    else text += snprintf(text, end - text, "%.1f km", to_turn / 1000) + 1;
    text += snprintf(text, end - text, "%s", points[next].turn ? points[next].street : GOAL) + 1;
    text += snprintf(text, end - text, "%d min  %.1f %s", (int)(left / 20 / 60 + 0.5f), left / (us ? 1609.344f : 1000), us ? "mi" : "km") + 1;
    phone_link_inject(MAP_TURN, out, (uint8_t *)text - out);
    if (turn != arrow) send_arrow(turn);
}

static void car(gauge_data_t *d, uint32_t ms)
{
    static const float tops[] = {48, 80, 115, 150, 200, 260}; // km/h at 6500 rpm in each gear
    const float kmh = speed * 3.6f, load = pull > 0.2f ? fmaxf(0.3f, pull / PULL) : speed > 1 && pull > -1 ? 0.2f : 0;
    const float late = pull > 1.5f ? 1 : 0.6f; // it shifts late only while it pulls hard
    int gear = 0;
    while (gear < 5 && kmh > tops[gear] * late) gear++;
    const float rpm = fmaxf(850, 6500 * kmh / tops[gear]);
    const float v[CH_COUNT] = {
        [CH_SPEED] = kmh, [CH_RPM] = rpm, [CH_BOOST] = load > 0.2f ? 130 * load : pull < -1 ? -76 : -62, [CH_COOLANT] = 91, [CH_VOLTS] = 14.1f + 0.1f * sinf(at / 60),
        [CH_GEAR] = gear + 1, [CH_FUEL] = 64, [CH_INTAKE] = 33 + 5 * load, [CH_TIMING] = load > 0.2f ? 14 : 27, [CH_THROTTLE] = 100 * load,
        [CH_AIRFLOW] = 4 + rpm / 6500 * 190 * load, [CH_TRANS] = 84, [CH_TIRE_FL] = 241, [CH_TIRE_FR] = 239, [CH_TIRE_RL] = 235, [CH_TIRE_RR] = 236};
    const float part = isnan(shown[0]) ? 1 : fminf(1, ms / 120.0f); // a needle does not jump
    for (int i = 0; i < CH_COUNT; i++) shown[i] = part == 1 || i == CH_SPEED || i == CH_GEAR ? v[i] : shown[i] + part * (v[i] - shown[i]);
    forward += part * (pull / 9.81f - forward);
    right += part / 3 * (fmaxf(-0.8f, fminf(0.8f, speed * speed * points[leg + 1].bend / 9.81f)) - right);
    d->link = LINK_LIVE;
    memcpy(d->v, shown, sizeof shown);
    d->g_forward = forward, d->g_right = right;
    if (hypotf(d->felt_right, d->felt_up) < 0.4f) d->felt_right = 0, d->felt_up = 1; // it lies on a table
    d->felt_right += right;
    d->limit = LIMIT;
    d->lever = arrived && speed == 0 ? 'P' : 'D';
    const bool us = gauge_ui_us();
    if (us != sprint_us) sprint_us = us, sprint_reset(&sprint, (sprint_result_t){NAN, NAN});
    static float reading; // three times a second, as from a car
    static uint32_t read;
    if (lv_tick_elaps(read) >= 300) reading = kmh, read = lv_tick_get();
    sprint_tick(&sprint, reading, forward, lv_tick_get(), us ? 96.56064f : 100);
    d->sprint = sprint;
}

void demo_begin(void)
{
    before = face_since = begun = lv_tick_get(), sent = before - 1000, counting = COUNT_S;
    face = -1, forward = right = 0;
    shown[0] = NAN; // no values yet
    sprint_us = gauge_ui_us();
    sprint_reset(&sprint, (sprint_result_t){NAN, NAN}); // the best times of the real car stay as they are
    if (read_points()) begin_lap(before);
}

void demo_tick(gauge_data_t *d)
{
    if (!points) return;
    const uint32_t now = lv_tick_get(), ms = now - before;
    before = now;
    if (counting) {
        const uint32_t past = (now - begun) / 1000;
        counting = past < COUNT_S ? COUNT_S - past : 0;
        gauge_ui_count(counting);
        if (counting) { // the map is ready behind the number
            if (now - sent >= 1000) sent = now, drive();
            car(d, ms);
            return;
        }
        waits = 0, lap_since = face_since = theme_since = now, sent = now - 1000;
    }
    if (arrived && speed == 0 && waits <= 0) begin_lap(now);
    for (uint32_t left = ms < 1000 ? ms : 1000; left;) {
        const uint32_t some = left < 20 ? left : 20;
        step(some / 1000.0f);
        left -= some;
    }
    if (now - sent >= 1000) sent = now, drive();
    car(d, ms);

    if (face != gauge_ui_face()) face = gauge_ui_face(), face_since = now;
    if (gauge_ui_map_visible()) { // stays up to the goal, and for the first part of the next drive
        const uint32_t lap = now - lap_since;
        if (now - theme_since >= THEME_MS) theme_since = now, gauge_ui_set_map_style((gauge_ui_map_style() + 1) % MAP_PHONE);
        if (now - face_since < FACE_MS || lap < FIRST_MAP_MS || lap > 2 * FIRST_MAP_MS) return;
    } else if (now - face_since < (gauge_ui_channels() == BIT_OF(CH_SPEED) ? SPRINT_MS : FACE_MS)) {
        return;
    }
    if (!gauge_ui_next()) face_since = now; // the settings are open, or the screen is off
}

size_t demo_say(uint8_t out[DEMO_SAYS])
{
    const uint16_t part = points ? at / points[count - 1].at * 65535 : 0, cm_s = speed * 100;
    memcpy(out, (const uint8_t[]){1, part, part >> 8, cm_s, cm_s >> 8, counting}, 6);
    return 6 + snprintf((char *)out + 6, DEMO_SAYS - 6, "%s", map_style_name(gauge_ui_map_style()));
}
