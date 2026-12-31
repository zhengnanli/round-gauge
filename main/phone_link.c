#include "phone_link.h"
#include <stdlib.h>
#include <string.h>
#include "card.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "host/ble_hs.h"
#include "map.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define NAME "Round Gauge"
#define FIRST 0x40
#define LAST 0x80
#define NOT_ON_CARD 0x80 // attribute error of the application

// 7d9a0001-52b1-4c5e-9a43-6f1b0c2e8d10; the characteristics have 0002 (to the gauge) and 0003 (from it)
#define UUID(n) BLE_UUID128_INIT(0x10, 0x8d, 0x2e, 0x0c, 0x1b, 0x6f, 0x43, 0x9a, 0x5e, 0x4c, 0xb1, 0x52, n, 0x00, 0x9a, 0x7d)
static const ble_uuid128_t service_uuid = UUID(1), stream_uuid = UUID(2), car_uuid = UUID(3);

static const char *TAG = "phone";
static QueueHandle_t queue;
static uint16_t phone = BLE_HS_CONN_HANDLE_NONE, stream_handle, car_handle;
static volatile bool listens;
static phone_message_t large; // arrives in parts
static size_t got;

static void forget(void)
{
    free(large.data);
    large = (phone_message_t){0};
    got = 0;
}

static volatile TickType_t injected; // when a message came from the demo or over USB
static volatile bool demo;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED; // the Bluetooth host, the user interface and the sensors use it
static pairing_t pairing = PAIRING_START;

static bool allowed(void)
{
    taskENTER_CRITICAL(&lock);
    const bool yes = pairing_allowed(&pairing);
    taskEXIT_CRITICAL(&lock);
    return yes;
}

static void notify(const uint8_t *data, size_t size)
{
    const uint16_t to = phone;
    if (to == BLE_HS_CONN_HANDLE_NONE || !listens) return;
    struct os_mbuf *m = ble_hs_mbuf_from_flat(data, size);
    if (m) ble_gatts_notify_custom(to, car_handle, m); // it frees m
}

static void tell(bool paired) { notify((const uint8_t[]){6, paired}, 2); }

static int pair(const uint8_t *data, size_t size)
{
    taskENTER_CRITICAL(&lock);
    const pair_answer_t answer = pairing_message(&pairing, data, size);
    taskEXIT_CRITICAL(&lock);
    ESP_LOGI(TAG, "%s", answer == PAIR_YES ? "The phone is paired" : answer == PAIR_WAIT ? "A phone wants to pair" : answer == PAIR_CLOSED ? "A phone wants to pair, but the page is closed or full" : "The phone is not paired");
    if (answer == PAIR_YES) tell(true);
    return answer;
}

void phone_link_unpair(int i)
{
    taskENTER_CRITICAL(&lock);
    const bool here = pairing_remove(&pairing, i);
    taskEXIT_CRITICAL(&lock);
    if (here) tell(false);
}

void phone_link_answer(bool yes)
{
    taskENTER_CRITICAL(&lock);
    const bool asked = pairing_answer(&pairing, yes);
    yes = pairing_allowed(&pairing);
    taskEXIT_CRITICAL(&lock);
    if (asked) tell(yes);
}

void phone_link_set_phones(const phones_t *phones) { pairing.phones = *phones; }

void phone_link_pairing(pairing_t *out)
{
    taskENTER_CRITICAL(&lock);
    *out = pairing;
    taskEXIT_CRITICAL(&lock);
}

void phone_link_page(bool open) { pairing.open = open; }

bool phone_link_tick(phones_t *phones)
{
    taskENTER_CRITICAL(&lock);
    const pairing_tick_t t = pairing_tick(&pairing);
    const bool changed = pairing.changed;
    pairing.changed = false;
    *phones = pairing.phones;
    taskEXIT_CRITICAL(&lock);
    if (t == PAIRING_TOO_LATE) phone_link_answer(false);
    const uint16_t who = phone;
    if (t == PAIRING_SEND_AWAY && who != BLE_HS_CONN_HANDLE_NONE) {
        ESP_LOGI(TAG, "This phone is not paired: disconnecting it");
        ble_gap_terminate(who, BLE_ERR_REM_USER_CONN_TERM);
    }
    return changed;
}

static bool send(phone_message_t m)
{
    if (xQueueSend(queue, &m, 0) == pdTRUE) return true;
    free(m.data);
    return false;
}

void phone_link_inject(uint8_t type, const uint8_t *data, size_t size)
{
    phone_message_t m = {type, size, malloc(size + 1)};
    if (!m.data) return;
    memcpy(m.data, data, size);
    injected = xTaskGetTickCount(), demo = type != 0;
    send(m);
}

// Returns an attribute error code. The phone sends its tiles again after an error.
static int take(const uint8_t *p, size_t n)
{
    if (n < 1) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    const uint8_t flags = *p, type = flags & 0x3F;
    p++, n--;
    if (type == 0) return BLE_ATT_ERR_UNLIKELY;
    if (type == MAP_PAIR) return pair(p, n);
    if (!allowed()) return PAIR_NO;
    if (type == MAP_UNPAIR) {
        pairing_t now;
        phone_link_pairing(&now);
        phone_link_unpair(now.current);
        return 0;
    }
    if (type == MAP_ASK) return n == 4 && card_has(p[0] | p[1] << 8, p[2] | p[3] << 8) ? 0 : NOT_ON_CARD;
    if ((flags & FIRST) && (flags & LAST)) {
        if (demo && xTaskGetTickCount() - injected > pdMS_TO_TICKS(3000)) demo = false;
        const uint32_t drive = 1 << MAP_POSITION | 1 << MAP_TURN | 1 << MAP_ARROW | 1 << MAP_ROAD | 1 << MAP_ROUTE | 1 << MAP_LIMIT | 1 << MAP_LANES | 1 << MAP_COLORS;
        if (demo && type < 32 && drive >> type & 1) return 0; // this drive hides the phone's
        phone_message_t m = {type, n, malloc(n + 1)};
        if (!m.data) return BLE_ATT_ERR_INSUFFICIENT_RES;
        memcpy(m.data, p, n);
        return send(m) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (flags & FIRST) {
        forget();
        if (n < 4) return BLE_ATT_ERR_UNLIKELY;
        large.type = type;
        large.size = p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
        if (large.size > MAP_MAX_MESSAGE) return BLE_ATT_ERR_UNLIKELY;
        large.data = malloc(large.size + 1);
        if (!large.data) return BLE_ATT_ERR_INSUFFICIENT_RES;
        p += 4, n -= 4;
    }
    if (!large.data || type != large.type || n > large.size - got) {
        forget();
        return BLE_ATT_ERR_UNLIKELY;
    }
    memcpy(large.data + got, p, n);
    got += n;
    if (!(flags & LAST)) return 0;
    if (got != large.size) {
        forget();
        return BLE_ATT_ERR_UNLIKELY;
    }
    phone_message_t m = large;
    large.data = NULL;
    forget();
    return send(m) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int on_write(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *c, void *arg)
{
    static uint8_t packet[512];
    uint16_t n;
    if (c->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (ble_hs_mbuf_to_flat(c->om, packet, sizeof packet, &n) != 0) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    int rc = take(packet, n);
    if (rc != 0 && rc != NOT_ON_CARD && (rc < PAIR_WAIT || rc > PAIR_CLOSED)) ESP_LOGW(TAG, "Message refused (0x%x)", rc);
    return rc;
}

static int on_read(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *c, void *arg) { return BLE_ATT_ERR_READ_NOT_PERMITTED; }

bool phone_link_connected(void) { return phone != BLE_HS_CONN_HANDLE_NONE; }

void phone_link_send(const uint8_t *data, size_t size)
{
    if (allowed()) notify(data, size);
}

static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &service_uuid.u, .characteristics = (struct ble_gatt_chr_def[]){
        {.uuid = &stream_uuid.u, .access_cb = on_write, .flags = BLE_GATT_CHR_F_WRITE, .val_handle = &stream_handle},
        {.uuid = &car_uuid.u, .access_cb = on_read, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &car_handle}, {0}}},
    {0}};

static void set_connected(bool yes)
{
    taskENTER_CRITICAL(&lock);
    pairing_connected(&pairing, yes);
    taskEXIT_CRITICAL(&lock);
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status == 0) {
            set_connected(true);
            phone = e->connect.conn_handle;
            ESP_LOGI(TAG, "Phone connected");
        } else {
            phone_link_advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "Phone disconnected (reason 0x%x)", e->disconnect.reason);
        phone = BLE_HS_CONN_HANDLE_NONE, listens = false;
        set_connected(false);
        forget();
        xQueueSend(queue, &(phone_message_t){0}, pdMS_TO_TICKS(200));
        phone_link_advertise();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (e->subscribe.attr_handle == car_handle) listens = e->subscribe.cur_notify;
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        phone_link_advertise();
        break;
    default:
        break;
    }
    return 0;
}

void phone_link_setup(void)
{
    queue = xQueueCreate(16, sizeof(phone_message_t));
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set(NAME));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
}

void phone_link_advertise(void)
{
    if (phone != BLE_HS_CONN_HANDLE_NONE || ble_gap_adv_active()) return;
    const struct ble_hs_adv_fields advert = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP, .uuids128 = &service_uuid, .num_uuids128 = 1,
        .uuids128_is_complete = 1};
    const struct ble_hs_adv_fields reply = {.name = (const uint8_t *)NAME, .name_len = strlen(NAME), .name_is_complete = 1};
    const struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN, .itvl_min = 320, .itvl_max = 400}; // 200 ms
    int rc = ble_gap_adv_set_fields(&advert);
    if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&reply);
    uint8_t own;
    if (rc == 0) rc = ble_hs_id_infer_auto(0, &own);
    if (rc == 0) rc = ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &params, on_gap, NULL);
    if (rc != 0 && rc != NOT_ON_CARD) ESP_LOGW(TAG, "Advertising did not start (rc %d)", rc);
}

bool phone_link_receive(phone_message_t *m, int wait_ms)
{
    return xQueueReceive(queue, m, pdMS_TO_TICKS(wait_ms)) == pdTRUE;
}
