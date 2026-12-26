#include "ble_link.h"
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "phone_link.h"

#define ADAPTER_NAME "IOS-Vlink" // Vgate iCar Pro 2S
#define UUID_CCCD 0x2902

// Serial services of OBD adapters. The iCar Pro 2S has the first one.
static const struct { uint16_t service, notify, write; } known[] = {
    {0x18F0, 0x2AF0, 0x2AF1}, {0xFFF0, 0xFFF1, 0xFFF2}, {0xFFE0, 0xFFE1, 0xFFE1}};
#define KNOWN (sizeof known / sizeof known[0])

static const char *TAG = "ble";
static SemaphoreHandle_t synced, step;  // step: the pending GATT or GAP operation ended
static StreamBufferHandle_t rx;
static ble_addr_t adapter;
static uint8_t own_addr_type;
static volatile bool found, step_ok;
static volatile uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t svc_start, svc_end, h_notify, h_write, h_cccd;
static uint8_t write_props;
static unsigned serial;                         // index into known[]
static device_t target;                         // no name and no address: the default adapter
static void (*on_seen)(const device_t *);       // set while discovering

static void finish(bool ok)
{
    step_ok = ok;
    xSemaphoreGive(step);
}

static bool wait_step(int rc, int timeout_ms, const char *what)
{
    if (rc == 0 && xSemaphoreTake(step, pdMS_TO_TICKS(timeout_ms)) == pdTRUE && step_ok) return true;
    ESP_LOGW(TAG, "%s failed (rc %d)", what, rc);
    return false;
}

static bool looks_like_obd(const struct ble_hs_adv_fields *f, const char *name)
{
    for (int i = 0; i < f->num_uuids16; i++)
        for (unsigned k = 0; k < KNOWN; k++)
            if (ble_uuid_u16(&f->uuids16[i].u) == known[k].service) return true;
    return strcasestr(name, "obd") || strcasestr(name, "vlink") || strcasestr(name, "v-link") || strcasestr(name, "vgate");
}

static void on_advert(const struct ble_gap_disc_desc *a)
{
    struct ble_hs_adv_fields f;
    if (found || ble_hs_adv_parse_fields(&f, a->data, a->length_data) != 0) return;
    device_t d = {.type = a->addr.type, .rssi = a->rssi};
    memcpy(d.addr, a->addr.val, sizeof d.addr);
    for (int i = 0; i < f.name_len && i < (int)sizeof d.name - 1; i++)
        d.name[i] = f.name[i] >= ' ' && f.name[i] < 127 ? f.name[i] : '?'; // the font has ASCII only
    d.obd = looks_like_obd(&f, d.name);
    if (on_seen) {
        if (d.name[0]) on_seen(&d);
        return;
    }
    // A private address changes with time, so such a device is known by its name.
    bool fixed = target.type == BLE_ADDR_PUBLIC || (target.addr[5] & 0xC0) == 0xC0;
    bool match = !target.name[0] ? strcmp(d.name, ADAPTER_NAME) == 0
               : fixed ? d.type == target.type && memcmp(d.addr, target.addr, sizeof d.addr) == 0
               : strcmp(d.name, target.name) == 0;
    if (!match) return;
    adapter = a->addr;
    found = true;
    ESP_LOGI(TAG, "Found the adapter, RSSI %d", a->rssi);
    finish(true);
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
    switch (e->type) {
    case BLE_GAP_EVENT_DISC:
        on_advert(&e->disc);
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (!found) finish(false);
        break;
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status == 0) conn = e->connect.conn_handle;
        finish(e->connect.status == 0);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "Disconnected (reason 0x%x)", e->disconnect.reason);
        conn = BLE_HS_CONN_HANDLE_NONE;
        finish(false);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (e->notify_rx.attr_handle == h_notify)
            for (struct os_mbuf *m = e->notify_rx.om; m; m = SLIST_NEXT(m, om_next))
                xStreamBufferSend(rx, m->om_data, m->om_len, 0);
        break;
    default:
        break;
    }
    return 0;
}

static int on_service(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_svc *s, void *arg)
{
    if (err->status == 0) svc_start = s->start_handle, svc_end = s->end_handle;
    else finish(err->status == BLE_HS_EDONE && svc_start);
    return 0;
}

static int on_characteristic(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_chr *ch, void *arg)
{
    if (err->status == 0) {
        uint16_t uuid = ble_uuid_u16(&ch->uuid.u);
        if (uuid == known[serial].notify) h_notify = ch->val_handle;
        if (uuid == known[serial].write) h_write = ch->val_handle, write_props = ch->properties;
    } else {
        finish(err->status == BLE_HS_EDONE && h_notify && h_write);
    }
    return 0;
}

static int on_descriptor(uint16_t c, const struct ble_gatt_error *err, uint16_t chr, const struct ble_gatt_dsc *d, void *arg)
{
    // The range runs to the end of the service: the first CCCD belongs to h_notify.
    if (err->status == 0) {
        if (!h_cccd && ble_uuid_u16(&d->uuid.u) == UUID_CCCD) h_cccd = d->handle;
    } else {
        finish(err->status == BLE_HS_EDONE && h_cccd);
    }
    return 0;
}

static int on_write(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *a, void *arg)
{
    finish(err->status == 0);
    return 0;
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_addr_type);
    xSemaphoreGive(synced);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_link_init(void)
{
    synced = xSemaphoreCreateBinary();
    step = xSemaphoreCreateBinary();
    rx = xStreamBufferCreate(1024, 1);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_hs_cfg.sync_cb = on_sync;
    phone_link_setup();
    nimble_port_freertos_init(host_task);
    xSemaphoreTake(synced, portMAX_DELAY);
    phone_link_advertise();
}

static void scan(int timeout_ms, const volatile bool *stop)
{
    // Active scan: the name may be in the scan response only.
    const struct ble_gap_disc_params p = {.passive = 0, .filter_duplicates = 0};
    found = false;
    xSemaphoreTake(step, 0);
    int rc = ble_gap_disc(own_addr_type, timeout_ms, &p, on_gap, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "Scan did not start (rc %d)", rc);
        vTaskDelay(pdMS_TO_TICKS(500));
        return;
    }
    for (int t = 0; t < timeout_ms + 1000 && !*stop; t += 100)
        // The end of an old connection signals too, so look at what the scan did.
        if (xSemaphoreTake(step, pdMS_TO_TICKS(100)) == pdTRUE && (found || !ble_gap_disc_active())) break;
    ble_gap_disc_cancel();
}

bool ble_link_scan(const device_t *d, int timeout_ms, const volatile bool *stop)
{
    target = d ? *d : (device_t){0};
    scan(timeout_ms, stop);
    return found && !*stop;
}

void ble_link_discover(void (*seen)(const device_t *), int timeout_ms, const volatile bool *stop)
{
    on_seen = seen;
    scan(timeout_ms, stop);
    on_seen = NULL;
}

static bool find_serial_service(void)
{
    for (serial = 0; serial < KNOWN && conn != BLE_HS_CONN_HANDLE_NONE; serial++) {
        const ble_uuid16_t svc = BLE_UUID16_INIT(known[serial].service);
        svc_start = 0;
        if (wait_step(ble_gattc_disc_svc_by_uuid(conn, &svc.u, on_service, NULL), 10000, "Service discovery")) return true;
    }
    return false;
}

connect_result_t ble_link_connect(void)
{
    svc_start = svc_end = h_notify = h_write = h_cccd = 0;
    xSemaphoreTake(step, 0);
    static const uint8_t notify_on[2] = {1, 0};
    // Each command waits for the next connection event, so ask for 7.5 to 15 ms.
    const struct ble_gap_conn_params fast = {
        .scan_itvl = 0x10, .scan_window = 0x10, .itvl_min = 6, .itvl_max = 12, .supervision_timeout = 256};
    if (!wait_step(ble_gap_connect(own_addr_type, &adapter, 10000, &fast, on_gap, NULL), 11000, "Connect"))
        return CONNECT_FAILED;
    if (!find_serial_service()) {
        bool still_there = conn != BLE_HS_CONN_HANDLE_NONE;
        ble_link_disconnect();
        return still_there ? CONNECT_NOT_OBD : CONNECT_FAILED;
    }
    bool ok = wait_step(ble_gattc_disc_all_chrs(conn, svc_start, svc_end, on_characteristic, NULL), 10000, "Characteristic discovery")
        && wait_step(ble_gattc_disc_all_dscs(conn, h_notify, svc_end, on_descriptor, NULL), 10000, "Descriptor discovery")
        && wait_step(ble_gattc_write_flat(conn, h_cccd, notify_on, sizeof notify_on, on_write, NULL), 5000, "Subscribe");
    if (!ok) {
        ble_link_disconnect();
        return CONNECT_FAILED;
    }
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc) == 0)
        ESP_LOGI(TAG, "Connected, service 0x%04x, interval %.2f ms", known[serial].service, desc.conn_itvl * 1.25);
    return CONNECT_OK;
}

void ble_link_disconnect(void)
{
    if (conn == BLE_HS_CONN_HANDLE_NONE) return;
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    for (int i = 0; i < 100 && conn != BLE_HS_CONN_HANDLE_NONE; i++) vTaskDelay(pdMS_TO_TICKS(20));
}

bool ble_link_command(const char *cmd, char *reply, size_t size, int timeout_ms)
{
    if (conn == BLE_HS_CONN_HANDLE_NONE) return false;
    char out[20]; // one write at the default ATT payload; all commands are shorter
    int len = snprintf(out, sizeof out, "%s\r", cmd);
    if (len >= (int)sizeof out) return false;

    xStreamBufferReset(rx);
    xSemaphoreTake(step, 0);
    // The reply itself confirms the command, so skip the acknowledgment if the adapter allows it.
    if (write_props & BLE_GATT_CHR_PROP_WRITE_NO_RSP) {
        if (ble_gattc_write_no_rsp_flat(conn, h_write, out, len) != 0) return false;
    } else if (!wait_step(ble_gattc_write_flat(conn, h_write, out, len, on_write, NULL), 3000, "Write")) {
        return false;
    }

    size_t n = 0;
    TickType_t start = xTaskGetTickCount(), limit = pdMS_TO_TICKS(timeout_ms);
    while (conn != BLE_HS_CONN_HANDLE_NONE) {
        TickType_t used = xTaskGetTickCount() - start;
        char c;
        if (used >= limit) break;
        // Wake at least each 200 ms to notice a dropped link.
        TickType_t wait = limit - used < pdMS_TO_TICKS(200) ? limit - used : pdMS_TO_TICKS(200);
        if (xStreamBufferReceive(rx, &c, 1, wait) != 1) continue;
        if (c == '>') {
            reply[n] = 0;
            return true;
        }
        if (c && n + 1 < size) reply[n++] = c;
    }
    reply[n] = 0;
    ESP_LOGW(TAG, "No prompt after '%s' (got '%s')", cmd, reply);
    return false;
}
