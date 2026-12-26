#include "max30105.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_PARTICLE_MAX30102
#define TAG "MAX30102"
enum { STRIDE = 6 };
#else
#define TAG "MAX30105"
enum { STRIDE = 9 };
#endif
#define TRY(call) ESP_RETURN_ON_ERROR(call, TAG, #call)

static esp_err_t read_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, len, 50);
}

esp_err_t max30105_start(i2c_master_dev_handle_t dev)
{
    uint8_t value;
    TRY(read_reg(dev, 0xff, &value, 1));
#if CONFIG_PARTICLE_MAX30102
    ESP_LOGI(TAG, "PART_ID=0x%02x (expected 0x15)", value);
#endif
    if (value != 0x15) return ESP_ERR_INVALID_RESPONSE;

    const uint8_t reset[] = {0x09, 0x40};
    TRY(i2c_master_transmit(dev, reset, sizeof reset, 50));
    for (int i = 0; i < 20; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
        TRY(read_reg(dev, 0x09, &value, 1));
        if (!(value & 0x40)) break;
    }
    if (value & 0x40) return ESP_ERR_TIMEOUT;

    const uint8_t settings[][2] = {
        {0x04, 0}, {0x05, 0}, {0x06, 0}, // FIFO pointers and overflow
        {0x08, 0},                       // no averaging or rollover
        {0x0a, 0x27},                    // 4096 nA, 100 Hz, 18 bits
#if CONFIG_PARTICLE_MAX30102
        {0x0c, 0x1f}, {0x0d, 0x1f},
        {0x09, 0x03},                    // red + IR, six FIFO bytes per sample
#else
        {0x0c, 0x1f}, {0x0d, 0x1f}, {0x0e, 0x1f},
        {0x11, 0x21}, {0x12, 0x03},      // red, IR, green
        {0x09, 0x07},                    // multi-LED mode
#endif
    };
    for (size_t i = 0; i < sizeof settings / sizeof settings[0]; ++i)
        TRY(i2c_master_transmit(dev, settings[i], 2, 50));
#if CONFIG_PARTICLE_MAX30102
    TRY(read_reg(dev, 0x09, &value, 1));
    if ((value & 0x87) != 3) return ESP_ERR_INVALID_RESPONSE;
#endif
    return ESP_OK;
}

static uint32_t adc(const uint8_t *p)
{
    return ((p[0] & 3u) << 16) | (p[1] << 8) | p[2];
}

esp_err_t max30105_read(i2c_master_dev_handle_t dev, smoke_sample_t out[SMOKE_BATCH_SIZE], int *count)
{
    uint8_t ptr[3], raw[SMOKE_BATCH_SIZE * STRIDE];
    *count = 0;
    TRY(read_reg(dev, 0x04, ptr, 3));
    if (ptr[1]) {
        ESP_LOGW(TAG, "FIFO overflow count=%u", ptr[1]);
        return ESP_ERR_INVALID_STATE;
    }
    int n = (ptr[0] + 32 - ptr[2]) % 32;
    if (!n) return ESP_OK;
    if (n > SMOKE_BATCH_SIZE) n = SMOKE_BATCH_SIZE;
    TRY(read_reg(dev, 0x07, raw, STRIDE * n));
    for (int i = 0; i < n; ++i) {
        const uint8_t *p = raw + STRIDE * i;
        out[i] = (smoke_sample_t){adc(p), adc(p + 3), STRIDE == 9 ? adc(p + 6) : 0};
    }
    *count = n;
    return ESP_OK;
}
