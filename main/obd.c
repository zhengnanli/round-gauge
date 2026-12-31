// ELM327 session for a 2025 Mustang EcoBoost (ISO 15765-4 CAN, 11-bit, 500 kbit/s).
#include "obd.h"
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "ble_link.h"

#define MAX_MISSES 5    // engine-speed reads without data before giving up
#define OTHER_TURNS 4   // one turn of these reads a channel that the face does not show, for the log
#define TIRE_TURNS 400  // between two readings of a tire for the log: it needs another module
#define REST_TURNS 100  // pause for a reading that the car does not answer
#define ENGINE "7E0"
#define BODY "726"

// value = big-endian integer of `bytes` bytes at `offset`, times scale, plus add
typedef struct {
    channel_t ch;
    const char *header, *cmd;
    int offset, bytes;
    float scale, add;
    bool flagged; // valid only if bit 0 of the first byte is set
} reading_t;

static const reading_t rpm = {CH_RPM, ENGINE, "010C", 0, 2, 0.25f, 0, false};
static const reading_t baro = {CH_BOOST, ENGINE, "0133", 0, 1, 1, 0, false};

// Read on each turn when the face shows them.
static const reading_t fast[] = {
    {CH_SPEED, ENGINE, "010D", 0, 1, 1, 0, false},
    {CH_BOOST, ENGINE, "010B", 0, 1, 1, 0, false}, // absolute; session subtracts baro
};

#define FAST ((int)(sizeof fast / sizeof fast[0]))

// One of these per turn.
static const reading_t slow[] = {
    {CH_COOLANT, ENGINE, "0105", 0, 1, 1, -40, false},
    {CH_VOLTS, ENGINE, "0142", 0, 2, 0.001f, 0, false},
    {CH_GEAR, ENGINE, "01A4", 1, 1, 1 / 16.0f, 0, true}, // high half of the byte
    {CH_FUEL, ENGINE, "012F", 0, 1, 100 / 255.0f, 0, false},
    {CH_INTAKE, ENGINE, "010F", 0, 1, 1, -40, false},
    {CH_TIMING, ENGINE, "010E", 0, 1, 0.5f, -64, false},
    {CH_THROTTLE, ENGINE, "0111", 0, 1, 100 / 255.0f, 0, false},
    {CH_AIRFLOW, ENGINE, "0166", 1, 2, 1 / 32.0f, 0, true},
    // Ford-specific. 2024 and newer Mustangs answer it: https://github.com/OBDb/Ford-Mustang (CC BY-SA 4.0). Not tried on this car yet
    {CH_LEVER, ENGINE, "221E23", 0, 1, 1, 0, false}, // 100 to 103: P, R, N, D
    // Ford-specific, confirmed on this car with PonyDash
    {CH_TRANS, ENGINE, "221E1C", 0, 2, 1 / 16.0f, 0, false},
    {CH_TIRE_FL, BODY, "222813", 0, 2, 6.894757f / 20, 0, false},
    {CH_TIRE_FR, BODY, "222814", 0, 2, 6.894757f / 20, 0, false},
    {CH_TIRE_RR, BODY, "222815", 0, 2, 6.894757f / 20, 0, false},
    {CH_TIRE_RL, BODY, "222816", 0, 2, 6.894757f / 20, 0, false},
};
#define SLOW ((int)(sizeof slow / sizeof slow[0]))

static const char *header; // the module the adapter addresses now
static bool link_ok;       // false once a command got no reply from the adapter

static bool command(const char *cmd, char *reply, size_t size)
{
    // A lost packet costs one retry, not the session.
    link_ok = ble_link_command(cmd, reply, size, 1500) || ble_link_command(cmd, reply, size, 2500);
    return link_ok;
}

// NAN when the car gave no usable data.
static float read_value(const reading_t *r)
{
    char cmd[12], raw[128], hex[128], prefix[8];
    if (header != r->header) {
        snprintf(cmd, sizeof cmd, "ATSH%s", r->header);
        if (!command(cmd, raw, sizeof raw)) return NAN;
        header = r->header;
    }
    // The final "1" tells the adapter to return after one reply.
    snprintf(cmd, sizeof cmd, "%s1", r->cmd);
    if (!command(cmd, raw, sizeof raw)) return NAN;

    int n = 0;
    for (const char *p = raw; *p; p++)
        if (isxdigit((unsigned char)*p)) hex[n++] = toupper((unsigned char)*p);
        else if (*p != ' ') hex[n++] = '\n';
    hex[n] = 0;

    // A positive reply repeats the request with 0x40 added to the service.
    snprintf(prefix, sizeof prefix, "%c%s", r->cmd[0] + 4, r->cmd + 1);
    size_t skip = strlen(prefix);
    for (char *line = strtok(hex, "\n"); line; line = strtok(NULL, "\n")) {
        if (strncmp(line, prefix, skip) != 0 || (int)strlen(line + skip) < 2 * (r->offset + r->bytes)) continue;
        unsigned first, byte, value = 0;
        if (r->flagged && (sscanf(line + skip, "%2x", &first) != 1 || !(first & 1))) return NAN;
        for (int i = 0; i < r->bytes; i++) {
            if (sscanf(line + skip + 2 * (r->offset + i), "%2x", &byte) != 1) return NAN;
            value = value << 8 | byte;
        }
        float v = value * r->scale + r->add;
        return r->ch == CH_GEAR ? floorf(v) : v;
    }
    return NAN;
}

static char question[330];
static volatile bool asked;

bool obd_ask(const char *text)
{
    if (asked || strlen(text) >= sizeof question || strspn(text, "0123456789ABCDEF") != 3 || text[3] != ' ') return false;
    for (const char *p = text + 3; *p; ) { // to the next space
        const char *cmd = p + 1;
        const size_t n = strspn(cmd, "0123456789ABCDEF");
        if (n < 4 || n > 12 || (cmd[n] && cmd[n] != ' ') || (strncmp(cmd, "01", 2) && strncmp(cmd, "09", 2) && strncmp(cmd, "22", 2))) return false;
        p = cmd + n;
    }
    strcpy(question, text);
    asked = true;
    return true;
}

static void answer(void)
{
    char *rest = question, cmd[24], raw[256];
    snprintf(cmd, sizeof cmd, "ATSH%s", strtok_r(question, " ", &rest));
    header = NULL; // the next reading sets its own
    if (!command(cmd, raw, sizeof raw)) return;
    for (const char *c; (c = strtok_r(NULL, " ", &rest)); ) {
        if (!command(c, raw, sizeof raw)) return;
        for (char *p = raw; *p; p++) if (*p == '\r' || *p == '\n') *p = ' ';
        printf("ASK %s %s: %s\n", question, c, raw);
    }
    asked = false;
}

static void put(gauge_data_t *d, channel_t ch, float v)
{
    if (ch != CH_LEVER) d->v[ch] = v;
    else d->lever = v >= 100 && v <= 103 ? "PRND"[(int)v - 100] : 0;
}

static bool setup(void)
{
    static const char *const cmds[] = {"ATE0", "ATL0", "ATS0", "ATH0", "ATAT1", "ATSP6"}; // SP6: CAN 11-bit, 500 kbit/s
    char reply[64];
    header = NULL;
    ble_link_command("ATZ", reply, sizeof reply, 5000);
    for (unsigned i = 0; i < sizeof cmds / sizeof cmds[0]; i++)
        if (!command(cmds[i], reply, sizeof reply)) return false;
    return true;
}

void obd_session(void (*publish)(const gauge_data_t *), const volatile bool *stop)
{
    gauge_data_t none = {.link = LINK_CONNECTING}, d;
    for (int i = 0; i < CH_COUNT; i++) none.v[i] = NAN;
    d = none;
    publish(&d);
    if (!setup()) return;

    asked = false; // it was for the last session
    float ambient = NAN;
    int misses = 0, next = 0, other = 0, failed[SLOW] = {0};
    unsigned rest_until[SLOW] = {0};

    for (unsigned turn = 1; !*stop; turn++) {
        // Engine speed is read on all faces: it shows that the car is awake.
        float value = read_value(&rpm);
        if (!link_ok) return;
        if (isnan(value)) {
            if (++misses < MAX_MISSES) continue;
            none.link = LINK_NO_ECU;
            publish(&none);
            return;
        }
        misses = 0;
        d.link = LINK_LIVE;
        d.v[CH_RPM] = value;
        publish(&d);

        if (asked) answer();
        if (!link_ok) return;

        uint32_t wanted = gauge_ui_channels();
        if (isnan(ambient)) {
            ambient = read_value(&baro);
            if (!link_ok) return;
            if (isnan(ambient)) ambient = 101.3f;
        }
        for (int i = 0; i < FAST; i++) {
            if (!(wanted & BIT_OF(fast[i].ch))) continue;
            value = read_value(&fast[i]);
            if (!link_ok) return;
            d.v[fast[i].ch] = fast[i].ch == CH_BOOST ? value - ambient : value;
            publish(&d);
        }
        for (int tried = 0; tried < SLOW; tried++) {
            int i = next;
            next = (next + 1) % SLOW;
            if (!(wanted & BIT_OF(slow[i].ch)) || turn < rest_until[i]) continue;
            value = read_value(&slow[i]);
            if (!link_ok) return;
            if (!isnan(value)) {
                failed[i] = 0;
                put(&d, slow[i].ch, value);
            } else if (++failed[i] >= 3) {
                put(&d, slow[i].ch, NAN);
                rest_until[i] = turn + REST_TURNS;
            }
            publish(&d);
            break;
        }
        // The log has all channels
        for (int tried = 0, all = SLOW + FAST; turn % OTHER_TURNS == 0 && tried < all; tried++) {
            const int i = other - FAST;
            const reading_t *r = i < 0 ? &fast[other] : &slow[i];
            other = (other + 1) % all;
            if (r->ch == CH_LEVER || wanted & BIT_OF(r->ch) || (i >= 0 && turn < rest_until[i])) continue;
            value = read_value(r);
            if (!link_ok) return;
            d.v[r->ch] = r->ch == CH_BOOST ? value - ambient : value;
            if (i >= 0) rest_until[i] = turn + (r->ch >= CH_TIRE_FL ? TIRE_TURNS : isnan(value) ? REST_TURNS : 0);
            publish(&d);
            break;
        }
    }
}
