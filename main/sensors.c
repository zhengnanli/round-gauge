#include "sensors.h"
#include <math.h>
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define IMU_ADDR 0x6B
#define IMU_WHO_AM_I 0x00
#define IMU_CTRL1 0x02
#define IMU_CTRL2 0x03
#define IMU_CTRL7 0x08
#define IMU_ACCEL 0x35
#define IMU_RESET 0x60
#define IMU_LSB_PER_G 8192.0f // at +-4 g
#define SETTLE_SAMPLES 50 // 1 s: sensor start and filter
#define RTC_ADDR 0x51
#define RTC_SECONDS 0x04
#define EXPANDER_ADDR 0x20
#define EXPANDER_INPUTS 0x00
#define EXPANDER_PWR 0x10 // high while pressed
#define I2C_TIMEOUT_MS 50

static const char *TAG = "sensors";
static i2c_master_dev_handle_t imu, rtc, expander;
static float smooth[3], still[3]; // board axes: right, up, out of the glass
static int samples;
static volatile bool zero = true;
static volatile int rotation;
static int up_side = -1;

static esp_err_t read_regs(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *data, size_t n)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, n, I2C_TIMEOUT_MS);
}

static esp_err_t write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    return i2c_master_transmit(dev, (uint8_t[]){reg, value}, 2, I2C_TIMEOUT_MS);
}

void sensors_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {.device_address = IMU_ADDR, .scl_speed_hz = 400000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &imu));
    cfg.device_address = RTC_ADDR;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &rtc));
    cfg.device_address = EXPANDER_ADDR;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &expander));

    uint8_t id = 0;
    esp_err_t err = read_regs(imu, IMU_WHO_AM_I, &id, 1);
    if (err == ESP_OK) err = write_reg(imu, IMU_RESET, 0xB0); // the chip keeps old settings over an ESP32 reset
    vTaskDelay(pdMS_TO_TICKS(50));
    if (err == ESP_OK) err = write_reg(imu, IMU_CTRL1, 0x40); // address auto-increment, little endian
    if (err == ESP_OK) err = write_reg(imu, IMU_CTRL2, 0x16); // +-4 g, 125 Hz
    if (err == ESP_OK) err = write_reg(imu, IMU_CTRL7, 0x01); // accelerometer on
    ESP_LOGI(TAG, "IMU id 0x%02x: %s", id, esp_err_to_name(err));
    int h, m, s;
    if (sensors_read_clock(&h, &m, &s)) ESP_LOGI(TAG, "The clock kept the time: %02d:%02d:%02d", h, m, s);
    else ESP_LOGW(TAG, "The clock has lost its time. The phone sets it.");
}

void sensors_set_rotation(int quarters) { rotation = quarters; }
int sensors_up_side(void) { return up_side; }

// At rest the reading points up. Follow it once it has stayed near one side for 1 s;
// between two sides, or with the board flat, keep the last answer.
static void find_up_side(void)
{
    static int candidate, count;
    float r = smooth[0], u = smooth[1];
    int side = -1;
    if (fabsf(u) > 0.5f && fabsf(u) > 2 * fabsf(r)) side = u > 0 ? 0 : 2;
    if (fabsf(r) > 0.5f && fabsf(r) > 2 * fabsf(u)) side = r > 0 ? 1 : 3;
    count = side == candidate ? count + 1 : 0;
    candidate = side;
    if (side >= 0 && count >= 50) up_side = side;
}

// Board axes to the axes of the turned picture.
static void to_picture(const float *board, float *out)
{
    out[0] = board[0], out[1] = board[1], out[2] = board[2];
    for (int i = 0; i < rotation; i++) {
        float right = out[0];
        out[0] = -out[1];
        out[1] = right;
    }
}

void sensors_zero_g(void) { zero = true; }

static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

bool sensors_read_g(float *right, float *forward)
{
    uint8_t b[6];
    if (read_regs(imu, IMU_ACCEL, b, 6) != ESP_OK) return false;
    int16_t x = b[0] | b[1] << 8, y = b[2] | b[3] << 8, z = b[4] | b[5] << 8;
    // Chip axes on this board: x = screen up, y = screen right, z = into the glass.
    const float a[3] = {y / IMU_LSB_PER_G, x / IMU_LSB_PER_G, -z / IMU_LSB_PER_G};
    for (int i = 0; i < 3; i++) smooth[i] += 0.2f * (a[i] - smooth[i]);
    if (samples < SETTLE_SAMPLES) {
        samples++;
        return false;
    }
    find_up_side();
    if (zero) {
        for (int i = 0; i < 3; i++) still[i] = smooth[i];
        zero = false;
        ESP_LOGI(TAG, "Zeroed at right %.2f, up %.2f, out %.2f g", still[0], still[1], still[2]);
    }

    // At standstill the reading points up. The glass faces the driver, so the car
    // moves into the glass; a gauge that lies flat uses the top of the screen.
    float rest[3], live[3];
    to_picture(still, rest);
    to_picture(smooth, live);
    float n = sqrtf(dot(rest, rest));
    const float up[3] = {rest[0] / n, rest[1] / n, rest[2] / n};
    float f[3] = {0, up[2] > 0.8f ? 1 : 0, up[2] > 0.8f ? 0 : -1};
    float k = dot(f, up);
    for (int i = 0; i < 3; i++) f[i] -= k * up[i];
    n = sqrtf(dot(f, f));
    if (n < 0.1f) return false;
    for (int i = 0; i < 3; i++) f[i] /= n;
    const float r[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]};
    const float moved[3] = {live[0] - rest[0], live[1] - rest[1], live[2] - rest[2]};
    *right = dot(moved, r);
    *forward = dot(moved, f);
    return true;
}

void sensors_read_felt(float *right, float *up)
{
    float live[3];
    to_picture(smooth, live);
    *right = live[0], *up = live[1];
}

bool sensors_pwr_button(void)
{
    uint8_t in;
    return read_regs(expander, EXPANDER_INPUTS, &in, 1) == ESP_OK && in & EXPANDER_PWR;
}

static int from_bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t to_bcd(int v) { return v / 10 << 4 | v % 10; }

bool sensors_read_clock(int *hour, int *minute, int *second)
{
    uint8_t b[3];
    // Bit 7 of the seconds: the clock lost power since it was set.
    if (read_regs(rtc, RTC_SECONDS, b, 3) != ESP_OK || b[0] & 0x80) return false;
    *second = from_bcd(b[0]);
    *minute = from_bcd(b[1] & 0x7F);
    *hour = from_bcd(b[2] & 0x3F);
    return true;
}

void sensors_set_clock(int hour, int minute, int second)
{
    const uint8_t b[] = {RTC_SECONDS, to_bcd(second), to_bcd(minute), to_bcd(hour)};
    esp_err_t err = i2c_master_transmit(rtc, b, sizeof b, I2C_TIMEOUT_MS);
    ESP_LOGI(TAG, "Clock set to %02d:%02d:%02d: %s", hour, minute, second, esp_err_to_name(err));
}

bool sensors_read_date(int *year, int *month, int *day)
{
    uint8_t b[4]; // day, day of the week, month, year
    if (read_regs(rtc, RTC_SECONDS + 3, b, 4) != ESP_OK) return false;
    *day = from_bcd(b[0] & 0x3F), *month = from_bcd(b[2] & 0x1F), *year = 2000 + from_bcd(b[3]);
    return *year >= 2024; // it starts in 2000
}

void sensors_set_date(int year, int month, int day)
{
    const uint8_t b[] = {RTC_SECONDS + 3, to_bcd(day), 0, to_bcd(month), to_bcd(year % 100)};
    ESP_ERROR_CHECK_WITHOUT_ABORT(i2c_master_transmit(rtc, b, sizeof b, I2C_TIMEOUT_MS));
}
