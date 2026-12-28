#include "trip.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef TRIP_ALL_BYTES // the test takes smaller ones
#define TRIP_ALL_BYTES (256u << 20)
#define TRIP_FILE_BYTES (16u << 20)
#endif
#define SAVE_ROWS 10       // the power goes without a warning: at most 5 s are lost
#define END_MS 60000       // without the engine computer
#define PART 480           // bytes in a line for the computer
#define BLOCK (64 * 1024)

static const struct { channel_t ch; const char *name; int digits; } columns[] = {
    {CH_SPEED, "speed_kmh", 0}, {CH_RPM, "rpm", 0}, {CH_BOOST, "boost_kpa", 0}, {CH_COOLANT, "coolant_c", 0}, {CH_VOLTS, "volts", 2}, {CH_GEAR, "gear", 0},
    {CH_FUEL, "fuel_pct", 1}, {CH_INTAKE, "intake_c", 0}, {CH_TIMING, "timing_deg", 1}, {CH_THROTTLE, "throttle_pct", 1}, {CH_AIRFLOW, "airflow_gs", 1},
    {CH_TRANS, "trans_c", 0}, {CH_TIRE_FL, "tire_fl_kpa", 0}, {CH_TIRE_FR, "tire_fr_kpa", 0}, {CH_TIRE_RL, "tire_rl_kpa", 0}, {CH_TIRE_RR, "tire_rr_kpa", 0}};
#define COLUMNS ((int)(sizeof columns / sizeof columns[0]))
_Static_assert(COLUMNS == CH_COUNT, "all channels are in the log");

#define ROWS_BYTES (SAVE_ROWS * 320)
static char dir[64], *rows; // on the heap: that is external memory on the board
static size_t used, written;
static int file = -1, waiting;
static unsigned last_live;
static bool usable;

// The number of a log, or -1 for all other files: those are never touched
static int number_of(const char *name)
{
    char *end;
    if (!isdigit((unsigned char)name[0])) return -1;
    const long n = strtol(name, &end, 10);
    const size_t length = strlen(name);
    return end - name == 6 && (*end == '_' || *end == '.') && length < 40 && !strcasecmp(name + length - 4, ".csv") ? (int)n : -1;
}

static bool path_of(char *out, size_t size, const char *name) { return snprintf(out, size, "%s/%s", dir, name) < (int)size; }

// Calls each() for all logs. The sum of their sizes is returned.
static uint64_t all_logs(void (*each)(const char *name, int number, size_t size, void *arg), void *arg)
{
    uint64_t sum = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d));) {
        char path[128];
        struct stat s;
        const int n = number_of(e->d_name);
        if (n < 0 || !path_of(path, sizeof path, e->d_name) || stat(path, &s) != 0) continue;
        sum += s.st_size;
        if (each) each(e->d_name, n, s.st_size, arg);
    }
    closedir(d);
    return sum;
}

typedef struct { int first, last; char oldest[48]; } range_t;
static void look(const char *name, int n, size_t size, void *arg)
{
    (void)size;
    range_t *r = arg;
    if (n > r->last) r->last = n;
    if (r->first < 0 || n < r->first) r->first = n, snprintf(r->oldest, sizeof r->oldest, "%s", name);
}

bool trip_open(const char *folder)
{
    trip_close();
    if (!rows) rows = malloc(ROWS_BYTES);
    if (!rows) return usable = false;
    if (snprintf(dir, sizeof dir, "%s/logs", folder) >= (int)sizeof dir) return usable = false;
    mkdir(dir, 0775); // it may be there
    struct stat s;
    return usable = stat(dir, &s) == 0 && S_ISDIR(s.st_mode);
}

static void save(void)
{
    if (file >= 0 && used && (write(file, rows, used) != (ssize_t)used || fsync(file) != 0)) { // full, or pulled out
        close(file);
        file = -1, usable = false;
    }
    written += used, used = 0, waiting = 0;
}

void trip_close(void)
{
    save();
    if (file >= 0) close(file);
    file = -1;
}

static void add(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void add(const char *format, ...)
{
    va_list a;
    va_start(a, format);
    const int n = vsnprintf(rows + used, ROWS_BYTES - used, format, a);
    va_end(a);
    if (n > 0 && used + n < ROWS_BYTES) used += n;
}

static void start(const gauge_data_t *d)
{
    range_t r = {-1, 0, ""};
    char path[128], name[48];
    while (all_logs(look, &r) > TRIP_ALL_BYTES - TRIP_FILE_BYTES && r.first >= 0) {
        if (!path_of(path, sizeof path, r.oldest) || unlink(path) != 0) break;
        r.first = -1;
    }
    if (d->year) snprintf(name, sizeof name, "%06d_%04d-%02d-%02d_%02d-%02d.csv", (r.last + 1) % 1000000, d->year, d->month, d->day, d->hour, d->minute);
    else snprintf(name, sizeof name, "%06d.csv", (r.last + 1) % 1000000);
    if (!path_of(path, sizeof path, name) || (file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0664)) < 0) {
        usable = false;
        return;
    }
    used = written = 0, waiting = 0;
    add("date,time,seconds,latitude,longitude,gps_kmh");
    for (int i = 0; i < COLUMNS; i++) add(",%s", columns[i].name);
    add(",g_right,g_forward\n");
}

void trip_tick(const gauge_data_t *d, unsigned ms)
{
    if (!usable) return;
    const bool live = d->link == LINK_LIVE;
    if (live) last_live = ms;
    if (file >= 0 && (written > TRIP_FILE_BYTES || (!live && ms - last_live > END_MS))) trip_close();
    if (!live) {
        if (file >= 0 && used) save();
        return;
    }
    if (file < 0) {
        if (!(d->v[CH_RPM] > 0)) return; // the engine has not started
        start(d);
        if (file < 0) return;
    }
    if (d->year) add("%04d-%02d-%02d", d->year, d->month, d->day);
    if (d->hour >= 0) add(",%02d:%02d:%02d", d->hour, d->minute, d->second);
    else add(",");
    add(",%u.%u", ms / 1000, ms / 100 % 10);
    if (d->located) add(",%.6f,%.6f,%.1f", d->latitude, d->longitude, d->gps_speed);
    else add(",,,");
    for (int i = 0; i < COLUMNS; i++)
        if (isnan(d->v[columns[i].ch])) add(",");
        else add(",%.*f", columns[i].digits, d->v[columns[i].ch]);
    add(",%.2f,%.2f\n", d->g_right, d->g_forward);
    if (++waiting >= SAVE_ROWS) save();
}

static void (*put_line)(const char *);
static int listed;
static void list(const char *name, int n, size_t size, void *arg)
{
    (void)n, (void)arg;
    listed++;
    char line[80];
    snprintf(line, sizeof line, "LOG %s %u", name, (unsigned)size);
    put_line(line);
}

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}

void trip_request(const char *what, void (*put)(const char *line))
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t line_size = PART / 3 * 4 + 40;
    uint8_t *part = malloc(PART);
    char *line = malloc(line_size);
    char name[48], path[128];
    unsigned at = 0;
    put_line = put;
    save();
    const int in = sscanf(what, "%47s %u", name, &at) >= 1 && number_of(name) >= 0 && path_of(path, sizeof path, name) ? open(path, O_RDONLY) : -1;
    if (in < 0 || !part || !line) {
        if (in >= 0) close(in);
        free(part), free(line);
        char end[24];
        listed = 0;
        all_logs(list, NULL);
        snprintf(end, sizeof end, "LOGS END %d", listed);
        put(end);
        return;
    }
    const unsigned end = at + BLOCK;
    lseek(in, at, SEEK_SET);
    for (ssize_t n; at < end && (n = read(in, part, at + PART < end ? PART : end - at)) > 0; at += n) {
        int k = snprintf(line, line_size, "LOGDATA %u %08x ", at, (unsigned)crc32_of(part, n));
        for (ssize_t i = 0; i < n; i += 3) {
            const uint32_t v = part[i] << 16 | (i + 1 < n ? part[i + 1] : 0) << 8 | (i + 2 < n ? part[i + 2] : 0);
            for (int j = 0; j < 4; j++) line[k++] = i + j > n ? '=' : digits[v >> (18 - 6 * j) & 63];
        }
        line[k] = 0;
        put(line);
    }
    close(in);
    free(part), free(line);
    put("LOGDATA END");
}
