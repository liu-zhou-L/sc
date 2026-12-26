#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "display.h"
#include "smoke.h"
#include "pulse_rate.h"
#include "oxygen.h"

#if CONFIG_PARTICLE_PHYSIO
#include "physio.h"
#include "telemetry.h"
#if !CONFIG_PARTICLE_LCD
#error "Physio requires LCD"
#endif
#endif
#define TAG "MAX30102"
#if CONFIG_PARTICLE_LCD
// Fixed 5x7 cells keep the values aligned as the ADC digit count changes.
static const uint8_t glyph[128][7]={
    ['0']={14,17,17,17,17,17,14},['1']={4,12,4,4,4,4,14},
    ['2']={14,17,1,2,4,8,31},['3']={30,1,1,14,1,1,30},
    ['4']={2,6,10,18,31,2,2},['5']={31,16,16,30,1,1,30},
    ['6']={14,16,16,30,17,17,14},['7']={31,1,2,4,8,8,8},
    ['8']={14,17,17,14,17,17,14},['9']={14,17,17,15,1,1,14},
    ['-']={0,0,0,31},['%']={25,26,2,4,8,11,19},
    ['F']={31,16,16,30,16,16,16},['K']={17,18,20,24,20,18,17},
    ['B']={30,17,17,30,17,17,30},['P']={30,17,17,30,16,16,16},
    ['M']={17,27,21,21,17,17,17},['S']={15,16,16,14,1,1,30},
    ['O']={14,17,17,17,17,17,14},['R']={30,17,17,30,20,18,17},
    ['E']={31,16,16,30,16,16,31},['D']={30,17,17,17,17,17,30},
    ['I']={14,4,4,4,4,4,14},['C']={15,16,16,16,16,16,15},
    ['T']={31,4,4,4,4,4,4},['A']={14,17,17,31,17,17,17},
    ['L']={16,16,16,16,16,16,31},['N']={17,25,25,21,19,19,17},
    ['G']={15,16,16,23,17,17,15},['W']={17,17,17,21,21,21,10}
};

static void row(int y,int scale,uint16_t color,const char *text,int width)
{
    static uint16_t pixels[192*42];
    int left=(width-((int)strlen(text)*6-1)*scale)/2;
    memset(pixels,0,width*7*scale*sizeof *pixels);
    for (;*text;text++,left+=6*scale) {
        const uint8_t *g=glyph[(unsigned char)*text];
        for (int r=0;r<7*scale;r++)
            for (int x=0;x<5*scale;x++)
                if (g[r/scale] & (16u>>(x/scale)))
                    pixels[r*width+left+x]=__builtin_bswap16(color);
    }
    display_region((240-width)/2,y,width,7*scale,pixels);
}

static void draw(const smoke_sample_t *sample,unsigned spo2,unsigned bpm)
{
    char text[24];
    static unsigned prev_spo2=~0u,prev_bpm=~0u;
    if (prev_spo2!=spo2) {
        if (spo2) snprintf(text,sizeof text,"%u%%",spo2);
        else strcpy(text,"--%");
        row(40,6,spo2?0x07ff:0x8410,text,156);
        prev_spo2=spo2;
    }
    if (prev_bpm!=bpm) {
        if (bpm) snprintf(text,sizeof text,"%u BPM",bpm);
        else strcpy(text,"-- BPM");
        row(94,3,0xffff,text,160);
        prev_bpm=bpm;
    }
    if (sample) snprintf(text,sizeof text,"RED %6" PRIu32,sample->red);
    else strcpy(text,"RED     --");
    row(132,3,0xfa89,text,184);
    if (sample) snprintf(text,sizeof text," IR %6" PRIu32,sample->ir);
    else strcpy(text," IR     --");
    row(162,3,0x5e7f,text,184);
#if !CONFIG_PARTICLE_PHYSIO
    const char *state=!sample?"I2C ERR":sample->red>=262143 || sample->ir>=262143?
                      "CLIP":sample->ir<6000?"LOW":spo2?"EST":"WAIT";
    row(196,2,spo2?0x47f3:0xff80,state,112);
#endif
}
#endif

#if CONFIG_PARTICLE_PHYSIO
void physio_display(const smoke_sample_t *sample,unsigned spo2,unsigned bpm,int ecg,unsigned leads)
{
    draw(sample,spo2,bpm);
    char text[16];
    if (leads) strcpy(text,"LEAD OFF");
    else if (ecg<0) strcpy(text,"ECG --");
    else snprintf(text,sizeof text,"ECG %4d",ecg);
    row(190,2,leads?0xf800:0x47f3,text,108);
    unsigned flags=telemetry_alarms();
    row(211,1,flags?0xf800:0xffff,flags?"ALARM":telemetry_gateway_online()?"LINK OK":"WAIT",80);
}
#endif

void app_main(void)
{
    ESP_LOGI(TAG,"SDA=%d SCL=%d addr=0x57 I2C=100kHz 100 Hz 18 bit",CONFIG_PARTICLE_SDA,CONFIG_PARTICLE_SCL);
#if CONFIG_PARTICLE_LCD
    display_init();
    row(18,2,0x07ff,"SPO2 EST",108);
#endif
#if CONFIG_PARTICLE_PHYSIO
    physio_start();
#endif
    ESP_ERROR_CHECK(smoke_init(CONFIG_PARTICLE_SDA,CONFIG_PARTICLE_SCL));
    uint32_t seq=0;
    for (;;) {
        esp_err_t err=smoke_restart();
        TickType_t last=xTaskGetTickCount();
#if !CONFIG_PARTICLE_PHYSIO
        if (err==ESP_OK) puts("sample,red,ir,spo2_est,bpm");
#endif
        while (err==ESP_OK) {
            smoke_sample_t batch[SMOKE_BATCH_SIZE];
            int n;
            err=smoke_read(batch,&n);
            if (err!=ESP_OK) break;
            if (n) last=xTaskGetTickCount();
            else if (xTaskGetTickCount()-last>=pdMS_TO_TICKS(1000)) {
                err=ESP_ERR_TIMEOUT;
                break;
            }
            for (int i=0;i<n;i++) {
                unsigned bpm=pulse_push(batch[i].ir);
                unsigned spo2=oxygen_push(batch[i].red,batch[i].ir,bpm);
#if CONFIG_PARTICLE_PHYSIO
                if (seq++%5==0) physio_optical(&batch[i],spo2,bpm);
#else
                printf("%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%u,%u\n",
                       seq++,batch[i].red,batch[i].ir,spo2,bpm);
#if CONFIG_PARTICLE_LCD
                if (seq%10==1) draw(&batch[i],spo2,bpm);
#endif
#endif
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        ESP_LOGW(TAG,"%s; retry in 2 s",esp_err_to_name(err));
        pulse_reset();
        oxygen_reset();
#if CONFIG_PARTICLE_PHYSIO
        physio_optical(NULL,0,0);
#elif CONFIG_PARTICLE_LCD
        draw(NULL,0,0);
#endif
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
