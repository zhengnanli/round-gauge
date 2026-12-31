// Desktop test of obd.c with scripted adapter replies.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ble_link.h"
#include "obd.h"

static const char *const table[][2] = {
    {"010C1", "010C1\r41 0C 19 18 \r\r"}, // echo and spaces
    {"010D1", "410D3D\r\r"}, {"010B1", "410BF0\r\r"}, {"01331", "413364\r\r"}, {"01051", "410583\r\r"},
    {"01421", "41423070\r\r"}, {"01A41", "41A40350047E\r\r"}, {"012F1", "412F80\r\r"}, {"010F1", "410F50\r\r"},
    {"010E1", "410E99\r\r"}, {"01661", "4166011000000000\r\r"}, {"221E1C1", "621E1C0540\r\r"},
    {"2228131", "62281302B2\r\r"}, {"2228141", "62281402B2\r\r"}, {"2228151", "62281502B2\r\r"},
    {"221E231", "621E2367\r\r"},
}; // no throttle and no rear-left tire: the car answers NO DATA
static int rpm_reads, stop_after, throttle_reads, questions;
static bool ecu_on, drop_link;
static volatile bool stop;
static uint32_t wanted;
static char header[8];
static gauge_data_t last;

uint32_t gauge_ui_channels(void) { return wanted; }

bool ble_link_command(const char *cmd, char *reply, size_t size, int timeout_ms)
{
    (void)timeout_ms;
    const char *r = "OK\r\r";
    if (!strncmp(cmd, "ATSH", 4)) snprintf(header, sizeof header, "%s", cmd + 4);
    if (cmd[0] != 'A') {
        if (!strcmp(cmd, "010C1") && ++rpm_reads > stop_after) {
            if (drop_link) return false;
            ecu_on = false;
        }
        if (!strcmp(cmd, "01111")) throttle_reads++;
        if (!strcmp(cmd, "22C150") || !strcmp(cmd, "22C154")) questions += !strcmp(header, "726");
        else assert(!strcmp(header, strncmp(cmd, "2228", 4) ? "7E0" : "726"));
        if (!strcmp(cmd, "010D1") && rpm_reads == 3) assert(obd_ask("726 22C150 22C154"));
        r = "NO DATA\r\r";
        for (unsigned i = 0; ecu_on && i < sizeof table / sizeof table[0]; i++)
            if (!strcmp(cmd, table[i][0])) r = table[i][1];
    }
    snprintf(reply, size, "%s", r);
    return true;
}

static void publish(const gauge_data_t *d) { last = *d; }
static bool near(channel_t ch, float want) { return fabsf(last.v[ch] - want) < 0.01f; }

int main(void)
{
    // Questions over USB: only what reads
    assert(!obd_ask("726 2EC15001") && !obd_ask("726 22C150 3101FF00") && !obd_ask("726 1003") && !obd_ask("726 14FFFFFF"));
    assert(!obd_ask("ATSH726 22C150") && !obd_ask("726 22C1;50") && !obd_ask("726 ") && !obd_ask("726") && !obd_ask("") && !obd_ask("726 22C150 ATMA"));

    // All channels, then the adapter disappears.
    ecu_on = drop_link = true, stop_after = 90, wanted = (1u << (CH_LEVER + 1)) - 1;
    obd_session(publish, &stop);
    assert(last.link == LINK_LIVE);
    assert(near(CH_RPM, 1606) && near(CH_SPEED, 61) && near(CH_BOOST, 140) && near(CH_COOLANT, 91));
    assert(near(CH_VOLTS, 12.4f) && near(CH_GEAR, 5) && near(CH_FUEL, 50.196f) && near(CH_INTAKE, 40));
    assert(near(CH_TIMING, 12.5f) && near(CH_AIRFLOW, 128) && near(CH_TRANS, 84) && near(CH_TIRE_FL, 237.869f));
    assert(isnan(last.v[CH_THROTTLE]) && isnan(last.v[CH_TIRE_RL]) && throttle_reads == 3);

    assert(last.lever == 'D' && questions == 2);
    // Ignition switched off while driving.
    rpm_reads = 0, ecu_on = true, drop_link = false, stop_after = 8, wanted = BIT_OF(CH_SPEED);
    obd_session(publish, &stop);
    assert(last.link == LINK_NO_ECU && isnan(last.v[CH_SPEED]) && last.lever == 0);
    // A stop request ends the session.
    stop = ecu_on = true, rpm_reads = 0;
    obd_session(publish, &stop);
    assert(rpm_reads == 0);
    puts("obd: all checks passed");
}
