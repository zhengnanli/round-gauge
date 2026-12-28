// Desktop test of trip.c with small limits: 40 KB for all logs, 10 KB for one.
#include <assert.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "trip.h"

static char folder[] = "/tmp/trip_test_XXXXXX", text[200000], first[80];
static int logs, data_lines;
static unsigned sum, largest;

static void put(const char *line)
{
    char name[48];
    unsigned size;
    if (!strncmp(line, "LOGDATA", 7)) data_lines += strcmp(line, "LOGDATA END") != 0;
    else if (sscanf(line, "LOG %47s %u", name, &size) == 2) {
        if (!logs++ || strcmp(name, first) < 0) strcpy(first, name);
        sum += size;
        if (size > largest) largest = size;
    }
}
static void ask(const char *what) { logs = data_lines = 0, sum = largest = 0, trip_request(what, put); }

static void read_file(const char *name)
{
    char path[200];
    snprintf(path, sizeof path, "%s/logs/%s", folder, name);
    FILE *f = fopen(path, "r");
    assert(f);
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
}

int main(void)
{
    assert(mkdtemp(folder));
    assert(!trip_open("/nowhere/at/all"));
    assert(trip_open(folder));
    unsigned ms = 1000;
    gauge_data_t d = {.link = LINK_SCANNING, .hour = -1};
    for (int i = 0; i < CH_COUNT; i++) d.v[i] = NAN;

    // Nothing is written without the car, or before the engine runs
    trip_tick(&d, ms);
    d.link = LINK_LIVE, d.v[CH_RPM] = 0;
    trip_tick(&d, ms += 500);
    ask("");
    assert(logs == 0);

    // One short drive, with and without a position
    d.v[CH_RPM] = 1606, d.v[CH_SPEED] = 61, d.v[CH_VOLTS] = 12.4f;
    d.year = 2026, d.month = 12, d.day = 27, d.hour = 18, d.minute = 5, d.second = 9;
    trip_tick(&d, ms += 500);
    d.located = true, d.latitude = 37.5, d.longitude = -122.25, d.gps_speed = 60.5f;
    trip_tick(&d, ms += 500);
    d.link = LINK_NO_ECU;
    trip_tick(&d, ms += 500); // the rows go to the card at once
    read_file("000001_2026-12-27_18-05.csv");
    assert(strstr(text, "date,time,seconds,latitude,longitude,gps_kmh,speed_kmh,rpm,boost_kpa,") == text);
    assert(strstr(text, "\n2026-12-27,18:05:09,2.0,,,,61,1606,,,12.40,"));
    assert(strstr(text, "\n2026-12-27,18:05:09,2.5,37.500000,-122.250000,60.5,61,1606,"));
    int commas[3] = {0}, row = 0;
    for (char *c = text; *c && row < 3; c++) commas[row] += *c == ',', row += *c == '\n';
    assert(row == 3 && commas[0] == 5 + CH_COUNT + 2 && commas[1] == commas[0] && commas[2] == commas[0]);

    // A short loss of the link continues the log, a long one starts the next
    d.link = LINK_LIVE;
    trip_tick(&d, ms += 30000);
    ask("");
    assert(logs == 1);
    d.link = LINK_SCANNING;
    trip_tick(&d, ms += 61000);
    d.link = LINK_LIVE;
    trip_tick(&d, ms += 500);
    ask("");
    assert(logs == 2);

    // A strange file in the folder stays
    char other[200];
    snprintf(other, sizeof other, "%s/logs/notes.csv", folder);
    FILE *f = fopen(other, "w");
    assert(f && fputs("mine", f) >= 0 && fclose(f) == 0);
    // Rolling: the oldest go, and the sum stays below the limit
    for (int i = 0; i < 2000; i++) {
        trip_tick(&d, ms += 500);
        if (i % 50) continue;
        ask("");
        assert(sum <= 40000 + 2000 && largest < 13000);
    }
    assert(logs >= 3 && strcmp(first, "000002") > 0);
    assert((f = fopen(other, "r")) && fclose(f) == 0);

    ask("");
    // The transfer: whole blocks, and names that lead out of the folder are refused
    char what[100];
    snprintf(what, sizeof what, " %s 0", first);
    ask(what);
    assert(data_lines > 10);
    ask(" ../../etc/passwd 0");
    assert(data_lines == 0);
    trip_close();
    char clean[250];
    snprintf(clean, sizeof clean, "rm -r '%s'", folder);
    assert(system(clean) == 0);
    puts("trip: all checks passed");
}
