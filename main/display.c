#include <string.h>
#include "display.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { BL = 2, DC = 8, CS = 9, CLK = 10, MOSI = 11, RST = 14 };
static spi_device_handle_t lcd;
static uint16_t line[240];

// GC9A01 register values from Espressif esp-bsp/components/lcd/esp_lcd_gc9a01
static const struct { uint8_t cmd, len, bytes[16]; } setup[] = {
    {0xfe, 0, {0x00}},
    {0xef, 0, {0x00}},
    {0xeb, 1, {0x14}},
    {0x84, 1, {0x60}},
    {0x85, 1, {0xff}},
    {0x86, 1, {0xff}},
    {0x87, 1, {0xff}},
    {0x8e, 1, {0xff}},
    {0x8f, 1, {0xff}},
    {0x88, 1, {0x0a}},
    {0x89, 1, {0x23}},
    {0x8a, 1, {0x00}},
    {0x8b, 1, {0x80}},
    {0x8c, 1, {0x01}},
    {0x8d, 1, {0x03}},
    {0x90, 4, {0x08, 0x08, 0x08, 0x08}},
    {0xff, 3, {0x60, 0x01, 0x04}},
    {0xC3, 1, {0x13}},
    {0xC4, 1, {0x13}},
    {0xC9, 1, {0x30}},
    {0xbe, 1, {0x11}},
    {0xe1, 2, {0x10, 0x0e}},
    {0xdf, 3, {0x21, 0x0c, 0x02}},
    {0xF0, 6, {0x45, 0x09, 0x08, 0x08, 0x26, 0x2a}},
    {0xF1, 6, {0x43, 0x70, 0x72, 0x36, 0x37, 0x6f}},
    {0xF2, 6, {0x45, 0x09, 0x08, 0x08, 0x26, 0x2a}},
    {0xF3, 6, {0x43, 0x70, 0x72, 0x36, 0x37, 0x6f}},
    {0xed, 2, {0x1b, 0x0b}},
    {0xae, 1, {0x77}},
    {0xcd, 1, {0x63}},
    {0x70, 9, {0x07, 0x07, 0x04, 0x0e, 0x0f, 0x09, 0x07, 0x08, 0x03}},
    {0xE8, 1, {0x34}},
    {0x60, 8, {0x38, 0x0b, 0x6D, 0x6D, 0x39, 0xf0, 0x6D, 0x6D}},
    {0x61, 8, {0x38, 0xf4, 0x6D, 0x6D, 0x38, 0xf7, 0x6D, 0x6D}},
    {0x62, 12, {0x38, 0x0D, 0x71, 0xED, 0x70, 0x70, 0x38, 0x0F, 0x71, 0xEF, 0x70, 0x70}},
    {0x63, 12, {0x38, 0x11, 0x71, 0xF1, 0x70, 0x70, 0x38, 0x13, 0x71, 0xF3, 0x70, 0x70}},
    {0x64, 7, {0x28, 0x29, 0xF1, 0x01, 0xF1, 0x00, 0x07}},
    {0x66, 10, {0x3C, 0x00, 0xCD, 0x67, 0x45, 0x45, 0x10, 0x00, 0x00, 0x00}},
    {0x67, 10, {0x00, 0x3C, 0x00, 0x00, 0x00, 0x01, 0x54, 0x10, 0x32, 0x98}},
    {0x74, 7, {0x10, 0x45, 0x80, 0x00, 0x00, 0x4E, 0x00}},
    {0x98, 2, {0x3e, 0x07}},
    {0x99, 2, {0x3e, 0x07}},
    {0x36, 1, {0x48}}, // MADCTL: reverse columns (MX), keep BGR
    {0x3a, 1, {0x55}}, {0x21, 0, {0}},
};

static void send_bytes(int dc, const void *bytes, size_t len)
{
    gpio_set_level(DC, dc);
    spi_transaction_t t = {.length = len * 8, .tx_buffer = bytes};
    ESP_ERROR_CHECK(spi_device_polling_transmit(lcd, &t));
}

static void command(uint8_t cmd, const uint8_t *data, int n)
{
    send_bytes(0, &cmd, 1);
    if (n) send_bytes(1, data, n);
}

static void window(int y, int height)
{
    command(0x2a, (uint8_t[]){0, 0, 0, 239}, 4);
    command(0x2b, (uint8_t[]){0, y, 0, y + height - 1}, 4);
    command(0x2c, NULL, 0);
}

#if !BUILD_GATEWAY && !CONFIG_PARTICLE_MAX30102
static void start_panel_task(void);
#endif

void display_init(void)
{
    gpio_config_t pins = {
        .pin_bit_mask = (1ULL << BL) | (1ULL << DC) | (1ULL << RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&pins));
    gpio_set_level(BL, 0);
    spi_bus_config_t bus = {
        .max_transfer_sz = 8192,
        .mosi_io_num = MOSI, .miso_io_num = -1, .sclk_io_num = CLK,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
    };
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 40000000, .spics_io_num = CS, .queue_size = 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &lcd));
    gpio_set_level(RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    command(0x11, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    for (size_t i = 0; i < sizeof setup / sizeof setup[0]; ++i)
        command(setup[i].cmd, setup[i].bytes, setup[i].len);
    window(0, 240);
    for (int y = 0; y < 240; ++y) send_bytes(1, line, sizeof line);
    command(0x29, NULL, 0);
    gpio_set_level(BL, 1);
#if !BUILD_GATEWAY && !CONFIG_PARTICLE_MAX30102
    start_panel_task();
#endif
}

#if BUILD_GATEWAY || CONFIG_PARTICLE_MAX30102
void display_region(int x, int y, int w, int h, const void *pixels)
{
    command(0x2a, (uint8_t[]){0, x, 0, x + w - 1}, 4);
    command(0x2b, (uint8_t[]){0, y, 0, y + h - 1}, 4);
    command(0x2c, NULL, 0);
    // A single RAMWR window. DMA uses internal RAM on the S3.
    static DMA_ATTR uint8_t staging[2][8192];
    spi_transaction_t transfers[2] = {0};
    const uint8_t *src = pixels;
    int bytes = w*h*2;
    int queued = 0, slot = 0;
    spi_transaction_t *done;
    gpio_set_level(DC, 1);
    while (bytes) {
        if (queued == 2) {
            ESP_ERROR_CHECK(spi_device_get_trans_result(lcd,&done,portMAX_DELAY));
            queued--;
        }
        int chunk = bytes < 8192 ? bytes : 8192;
        memcpy(staging[slot],src,chunk);
        // The SPI driver fills rxlength even on TX-only transfers. Reset it for the short tail.
        transfers[slot] = (spi_transaction_t){.length = chunk * 8};
        transfers[slot].tx_buffer=staging[slot];
        ESP_ERROR_CHECK(spi_device_queue_trans(lcd,&transfers[slot],portMAX_DELAY));
        queued++;
        slot ^= 1;
        src += chunk;
        bytes -= chunk;
    }
    while (queued-- > 0)
        ESP_ERROR_CHECK(spi_device_get_trans_result(lcd,&done,portMAX_DELAY));
}
#else
#include "freertos/queue.h"
#include "labels.h"
#include "procotol.h"
#if CONFIG_PARTICLE_ESPNOW
#include "telemetry.h"
#endif

typedef struct {
    smoke_sample_t sample;
    TickType_t time;
    bool valid;
} reading_t;

static QueueHandle_t readings;

void display_update(const smoke_sample_t *sample)
{
    reading_t r = {.valid = sample != NULL, .time = xTaskGetTickCount()};
    if (sample) r.sample = *sample;
    xQueueOverwrite(readings, &r);
}

typedef enum { BOOT, WAITING, NORMAL, FAULT, ALERT } state_t;

static state_t state_for(const reading_t *r, bool started)
{
#if CONFIG_PARTICLE_ESPNOW
    if (telemetry_alarms()) return ALERT;
#endif
    if (!started) return BOOT;
    if (!r->valid) return FAULT;
#if CONFIG_PARTICLE_IR_LIMIT > 0
    if (r->sample.ir >= CONFIG_PARTICLE_IR_LIMIT) return ALERT;
#endif
#if CONFIG_PARTICLE_ESPNOW
    if (telemetry_gateway_online()) return NORMAL;
#endif
    return WAITING;
}

static void label_row(const uint8_t *bits, int width, int x, int y, uint16_t color)
{
    for (int i = 0; i < width; ++i) {
        if (bits[(y * width + i) / 8] & (0x80 >> (i % 8)))
            line[x + i] = __builtin_bswap16(color);
    }
}

static void render_data(state_t state, uint16_t color, const reading_t *reading)
{
    static const uint8_t *const titles[] = {
        label_boot, label_waiting, label_normal, label_fault, label_alert
    };
    static const uint8_t *const channels[] = {label_red, label_infrared, label_green};
    static const uint16_t colors[] = {0xfb8e, 0xfda4, 0x47f3};
    static const uint16_t font[] = {
        075557, 026227, 071747, 071717, 055711, 074717,
        074757, 071111, 075757, 075717, 000700,
    };
    const uint8_t *heading = titles[state];
#if CONFIG_PARTICLE_ESPNOW
    uint16_t flags=telemetry_alarms();
    if (flags) {
        heading=label_warning;
        if (flags & ALARM_SMOKE) heading=label_smoke;
        if (flags & ALARM_FALL) heading=label_fall;
        if (flags & ALARM_SOS) heading=label_sos;
    }
#endif
    const smoke_sample_t *s=&reading->sample;
    bool blank = !reading->valid;
    uint32_t values[] = {s->red, s->ir, s->green};
    window(123, 96);
    for (int y = 0; y < 96; y++) {
        memset(line, 0, sizeof line);
        if (y < 22) {
#if CONFIG_PARTICLE_DEMO
            label_row(label_demo, 40, 56, y, 0xfe48);
            label_row(heading, 80, 104, y, color);
#else
            label_row(heading, 80, 80, y, color);
#endif
        } else if (y >= 26) {
            int row = (y - 26) / 24, dy = (y - 26) % 24;
            if (dy < 22) label_row(channels[row], 40, 59, dy, colors[row]);
            if (dy >= 4 && dy < 19) {
                uint32_t v = values[row];
                for (int d = 5; d >= 0; --d) {
                    uint16_t glyph = font[blank ? 10 : v % 10];
                    v /= 10;
                    for (int x = 0; x < 9; ++x)
                        if (glyph & (1 << (14 - 3 * ((dy - 4) / 3) - x / 3)))
                            line[110 + d * 12 + x] = 0xffff;
                }
            }
        }
        send_bytes(1, line, sizeof line);
    }
}

static void panel_task(void *arg)
{
    reading_t r = {0};
    bool started = false, bright = true;
    int previous = -1;
    TickType_t last = xTaskGetTickCount();
    const TickType_t boot_at = last;
    for (;;) {
        bool fresh = xQueueReceive(readings, &r, pdMS_TO_TICKS(50)) == pdTRUE;
        started |= fresh;
        TickType_t now = xTaskGetTickCount();
        if (!started && now - boot_at >= pdMS_TO_TICKS(1500)) started = true;
        if (r.valid && now - r.time >= pdMS_TO_TICKS(1500)) r.valid = false;
        state_t state = state_for(&r, started);
        bool changed = previous != (int)state;
        static const uint16_t lamps[] = {
            [BOOT] = 0x021f, [WAITING] = 0x021f, [NORMAL] = 0x07e0,
            [FAULT] = 0xffe0, [ALERT] = 0xf800,
        };
        static const uint16_t titles[] = {
            [BOOT] = 0x65bf, [WAITING] = 0x65bf, [NORMAL] = 0x47f3,
            [FAULT] = 0xffe0, [ALERT] = 0xfb8e,
        };
        uint16_t color = lamps[state];
        if (changed || now - last >= pdMS_TO_TICKS(state == ALERT ? 250 : 500)) {
            bright = changed || !bright;
            last = now;
            window(0, 120);
            for (int x = 0; x < 240; ++x)
                line[x] = bright ? __builtin_bswap16(color) : 0;
            for (int y = 0; y < 120; ++y) send_bytes(1, line, sizeof line);
        }
        if (changed || fresh) render_data(state, titles[state], &r);
        previous = state;
    }
}

static void start_panel_task(void)
{
    readings = xQueueCreate(1, sizeof(reading_t));
    ESP_ERROR_CHECK(readings ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(panel_task, "lcd_status", 4096, NULL, 3, NULL)
                    == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
#endif
