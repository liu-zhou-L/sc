#include "sdkconfig.h"
#include "smoke.h"
#if CONFIG_PARTICLE_MAX30102
#include "esp_log.h"
#include "driver/gpio.h"
#endif
#include "max30105.h"

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t sensor;
static bool running;

esp_err_t smoke_init(int sda, int scl)
{
    if (bus) return ESP_ERR_INVALID_STATE;
    if (sda == scl) return ESP_ERR_INVALID_ARG;
    const i2c_master_bus_config_t pins = {
        .i2c_port = I2C_NUM_0, .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = sda, .scl_io_num = scl, .glitch_ignore_cnt = 7,
#if CONFIG_PARTICLE_MAX30102
        // Weak pull-ups supplement the module pull-ups on the 100 kHz bus.
        .flags.enable_internal_pullup = true,
#endif
    };
    const i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x57,
#if CONFIG_PARTICLE_MAX30102
        .scl_speed_hz = 100000,
#else
        .scl_speed_hz = 400000,
#endif
    };
    esp_err_t err = i2c_new_master_bus(&pins, &bus);
    if (err != ESP_OK) return err;
    err = i2c_master_bus_add_device(bus, &device, &sensor);
    if (err != ESP_OK) smoke_deinit();
    return err;
}

esp_err_t smoke_restart(void)
{
    if (!sensor) return ESP_ERR_INVALID_STATE;
#if CONFIG_PARTICLE_MAX30102
    running = false;
    esp_err_t reset = i2c_master_bus_reset(bus);
    if (reset != ESP_OK) return reset;
    int sda = gpio_get_level(CONFIG_PARTICLE_SDA);
    int scl = gpio_get_level(CONFIG_PARTICLE_SCL);
    if (!sda || !scl) {
        ESP_LOGW("MAX30102", "Bus stuck: idle SDA=%d SCL=%d; skipping probe", sda, scl);
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t probe = i2c_master_probe(bus, 0x57, 50);
    ESP_LOGI("MAX30102", "I2C reset OK; idle SDA=%d SCL=%d; probe 0x57: %s",
             sda, scl, esp_err_to_name(probe));
    if (probe != ESP_OK) return probe;
#endif
    esp_err_t err = max30105_start(sensor);
    running = err == ESP_OK;
    return err;
}

esp_err_t smoke_read(smoke_sample_t out[SMOKE_BATCH_SIZE], int *count)
{
    if (!count) return ESP_ERR_INVALID_ARG;
    *count = 0;
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!running) return ESP_ERR_INVALID_STATE;
    esp_err_t err = max30105_read(sensor, out, count);
    if (err != ESP_OK) running = false;
    return err;
}

esp_err_t smoke_deinit(void)
{
    running = false;
    if (sensor) {
        esp_err_t err = i2c_master_bus_rm_device(sensor);
        if (err != ESP_OK) return err;
        sensor = NULL;
    }
    if (!bus) return ESP_OK;
    esp_err_t err = i2c_del_master_bus(bus);
    if (err == ESP_OK) bus = NULL;
    return err;
}
