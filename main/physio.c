#include <math.h>
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "physio.h"
#include "telemetry.h"
#include "ecg_rate.h"

enum { OUT=17, PLUS=18, MINUS=21 };
_Static_assert(CONFIG_PARTICLE_SDA==15 && CONFIG_PARTICLE_SCL==16,"Physio requires SDA15 SCL16");
typedef struct {
    smoke_sample_t sample;
    unsigned spo2;
    TickType_t at;
    bool valid;
} optical_t;
typedef struct { optical_t optical; int ecg; unsigned leads,bpm; } screen_t;
static QueueHandle_t optical,screen;

void physio_optical(const smoke_sample_t *sample,unsigned spo2)
{
    optical_t v={.valid=sample!=NULL,.at=xTaskGetTickCount(),.spo2=spo2};
    if (sample) v.sample=*sample;
    xQueueOverwrite(optical,&v);
}

static void panel(void *arg)
{
    screen_t s;
    for (;;) {
        xQueueReceive(screen,&s,portMAX_DELAY);
        physio_display(s.optical.valid?&s.optical.sample:NULL,s.optical.spo2,s.bpm,
                       s.ecg,s.leads);
    }
}

static void capture(void *arg)
{
    adc_unit_t unit;
    adc_channel_t channel;
    adc_oneshot_unit_handle_t adc;
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(OUT,&unit,&channel));
    adc_oneshot_unit_init_cfg_t cfg={.unit_id=unit};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&cfg,&adc));
    adc_oneshot_chan_cfg_t chan={.atten=ADC_ATTEN_DB_12,.bitwidth=ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc,channel,&chan));
    gpio_config_t pins={.mode=GPIO_MODE_INPUT,.pin_bit_mask=(1ULL<<PLUS)|(1ULL<<MINUS),
                        .pull_down_en=GPIO_PULLDOWN_ENABLE};
    ESP_ERROR_CHECK(gpio_config(&pins));
    TickType_t tick=xTaskGetTickCount();
    unsigned stable=0,alarm=0;
    for (;;) {
        physio_raw_t wave={0};
        unsigned leads=0;
        int value=-1;
        unsigned bpm=0;
        for (int j=0;j<ECG_COUNT;j++) {
            xTaskDelayUntil(&tick,pdMS_TO_TICKS(10));
            leads=(gpio_get_level(PLUS)?RAW_LO_PLUS:0)|(gpio_get_level(MINUS)?RAW_LO_MINUS:0);
            if (!!leads==!!alarm) stable=0;
            else if (++stable>=50) {
                alarm=leads?ALARM_ELECTRODE:0;
                stable=0;
            }
            if (leads || adc_oneshot_read(adc,channel,&value)!=ESP_OK) value=-1;
            bpm=ecg_rate_push(value);
            wave.ecg[j]=value<0?ECG_GAP:(uint16_t)value;
        }
        wave.flags=leads;
        screen_t s={.ecg=value,.leads=leads};
        optical_t *v=&s.optical;
        if (!xQueuePeek(optical,v,0) || xTaskGetTickCount()-v->at>pdMS_TO_TICKS(500))
            *v=(optical_t){0};
        if (v->valid) {
            wave.red=v->sample.red;
            wave.ir=v->sample.ir;
            wave.flags|=RAW_OPTICAL;
        }
        s.bpm=bpm;
        struct PhysioData result={.heart_rate=bpm,.spo2=v->spo2,.temperature=NAN,
            .valid=(bpm?1:0)|(v->spo2?2:0),.alarm=alarm};
        telemetry_physio(&result,&wave);
        xQueueOverwrite(screen,&s);
        unsigned reports,waves,paired;
        telemetry_counts(&reports,&waves,&paired);
        ESP_LOGI("physio","online=%d red=%lu ir=%lu bpm=%u spo2=%u ecg=%d leads=%u tx=%u wave=%u paired=%u",
                 telemetry_gateway_online(),(unsigned long)wave.red,(unsigned long)wave.ir,
                 bpm,v->spo2,value,leads,reports,waves,paired);
    }
}

void physio_start(void)
{
    optical=xQueueCreate(1,sizeof(optical_t));
    screen=xQueueCreate(1,sizeof(screen_t));
    ESP_ERROR_CHECK(optical && screen?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(telemetry_start());
    ESP_ERROR_CHECK(xTaskCreate(panel,"vitals_lcd",4096,NULL,3,NULL)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreate(capture,"ad8232",4096,NULL,5,NULL)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
}
