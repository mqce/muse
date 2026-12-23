#include "imu_tap.h"

#include <atomic>
#include <math.h>

extern "C" {
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
}

namespace {

constexpr char kTag[] = "muse_imu";
constexpr uint8_t kAddr = 0x6b;
constexpr int kOdrHz = 250;
constexpr int kPeriodMs = 4;
constexpr float kLsbPerG = 4096.0f;
constexpr float kGravK = 0.04f;
constexpr float kQuietG = 0.28f;
constexpr float kTapG = 0.85f;
constexpr int kSpikeMax = 12;
constexpr int kSettleMax = 40;
constexpr int kQuietNeed = 4;
constexpr uint32_t kTapMinGapMs = 70;
constexpr uint32_t kTapMaxGapMs = 500;
constexpr uint32_t kAfterDoubleMs = 400;

i2c_master_dev_handle_t dev = nullptr;
std::atomic<bool> ready{false};
std::atomic<bool> doubleTap{false};
std::atomic<bool> cancelReq{false};

struct Detector {
    bool primed = false;
    float grav[3] = {};
    int quietN = 0;
    int spikeN = 0;
    int settleN = -1;
    int settledN = 0;
    int taps = 0;
    uint32_t firstTapAt = 0;
    uint32_t ignoreUntil = 0;
};

Detector det;

esp_err_t readRegs(uint8_t reg, uint8_t* data, size_t n)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, n, 20);
}

esp_err_t writeReg(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return i2c_master_transmit(dev, data, sizeof(data), 20);
}

float norm3(const float v[3])
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

void resetDetector()
{
    det.quietN = 0;
    det.spikeN = 0;
    det.settleN = -1;
    det.settledN = 0;
    det.taps = 0;
    det.firstTapAt = 0;
}

void noteTap(uint32_t now)
{
    if (det.taps == 0) {
        det.taps = 1;
        det.firstTapAt = now;
        ESP_LOGI(kTag, "tap 1");
        return;
    }
    const uint32_t gap = now - det.firstTapAt;
    if (gap < kTapMinGapMs) {
        ESP_LOGI(kTag, "tap ignored: too soon (%u ms)", static_cast<unsigned>(gap));
        return;
    }
    if (gap > kTapMaxGapMs) {
        det.taps = 1;
        det.firstTapAt = now;
        ESP_LOGI(kTag, "tap 1 (restart)");
        return;
    }
    det.taps = 0;
    det.ignoreUntil = now + kAfterDoubleMs;
    doubleTap.store(true);
    ESP_LOGI(kTag, "double tap (%u ms)", static_cast<unsigned>(gap));
}

void feed(const float a[3], uint32_t now)
{
    if (cancelReq.exchange(false)) {
        resetDetector();
    }
    if (!det.primed) {
        det.grav[0] = a[0];
        det.grav[1] = a[1];
        det.grav[2] = a[2];
        det.primed = true;
        return;
    }

    float lin[3];
    for (int i = 0; i < 3; ++i) {
        lin[i] = a[i] - det.grav[i];
        det.grav[i] += kGravK * lin[i];
    }
    const float motion = norm3(lin);
    const bool quiet = motion < kQuietG;

    if (det.ignoreUntil != 0) {
        if (static_cast<int32_t>(now - det.ignoreUntil) < 0) {
            det.quietN = quiet ? det.quietN + 1 : 0;
            return;
        }
        det.ignoreUntil = 0;
    }
    if (det.taps == 1 && now - det.firstTapAt > kTapMaxGapMs) {
        det.taps = 0;
    }

    if (det.spikeN) {
        if (motion < kQuietG) {
            det.spikeN = 0;
            det.settleN = 0;
            det.settledN = 0;
        } else if (++det.spikeN > kSpikeMax) {
            det.spikeN = 0;
            det.quietN = 0;
        }
        return;
    }

    if (det.settleN >= 0) {
        ++det.settleN;
        det.settledN = quiet ? det.settledN + 1 : 0;
        if (motion > kTapG || (det.settleN > kSettleMax && det.settledN < kQuietNeed)) {
            det.settleN = -1;
            det.quietN = 0;
        } else if (det.settledN >= kQuietNeed) {
            det.settleN = -1;
            det.quietN = det.settledN;
            noteTap(now);
        }
        return;
    }

    if (det.quietN >= kQuietNeed && motion > kTapG) {
        det.spikeN = 1;
        det.quietN = 0;
        return;
    }
    det.quietN = quiet ? det.quietN + 1 : 0;
}

bool readSample(float a[3])
{
    uint8_t status = 0;
    uint8_t data[6] = {};
    if (readRegs(0x2e, &status, 1) != ESP_OK) {
        return false;
    }
    if ((status & 1) == 0) {
        return false;
    }
    if (readRegs(0x35, data, sizeof(data)) != ESP_OK) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        const int16_t raw = static_cast<int16_t>(static_cast<uint16_t>(data[2 * i]) |
                                                 (static_cast<uint16_t>(data[2 * i + 1]) << 8));
        a[i] = static_cast<float>(raw) / kLsbPerG;
    }
    return true;
}

esp_err_t enableImu(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = kAddr,
        .scl_speed_hz = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &dev);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t id = 0;
    if ((err = readRegs(0x00, &id, 1)) != ESP_OK) {
        return err;
    }
    if (id != 5) {
        return ESP_ERR_NOT_FOUND;
    }
    if ((err = writeReg(0x60, 0xb0)) != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    uint8_t result = 0;
    if ((err = readRegs(0x4d, &result, 1)) != ESP_OK) {
        return err;
    }
    if (result != 0x80) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if ((err = writeReg(0x02, 0x40)) != ESP_OK) {
        return err;
    }
    // ±8 g, 250 Hz, accelerometer only.
    if ((err = writeReg(0x03, 0x25)) != ESP_OK) {
        return err;
    }
    return writeReg(0x08, 0x01);
}

void imuTask(void*)
{
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        float a[3];
        if (readSample(a)) {
            feed(a, static_cast<uint32_t>(esp_timer_get_time() / 1000));
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kPeriodMs));
    }
}

}  // namespace

bool imu_tap_begin()
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == nullptr) {
        ESP_LOGE(kTag, "I2C bus missing");
        return false;
    }
    const esp_err_t err = enableImu(bus);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "QMI8658 init failed: %s", esp_err_to_name(err));
        return false;
    }
    if (xTaskCreate(imuTask, "muse_imu", 4096, nullptr, 5, nullptr) != pdPASS) {
        ESP_LOGE(kTag, "imu task failed");
        return false;
    }
    ready.store(true);
    ESP_LOGI(kTag, "QMI8658 ready: %d Hz ±8g", kOdrHz);
    return true;
}

bool imu_tap_ready()
{
    return ready.load();
}

bool imu_tap_take_double()
{
    return doubleTap.exchange(false);
}

void imu_tap_cancel()
{
    cancelReq.store(true);
    doubleTap.store(false);
}
