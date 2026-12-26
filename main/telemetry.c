#include <stdio.h>
#include <strings.h>
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include "telemetry.h"
#include "wire.h"
#include "smoke_alarm.h"
#include "radio.h"
#include "esp_random.h"
#include "esp_check.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define TAG "espnow"
#define TRY(call) ESP_RETURN_ON_ERROR(call, TAG, #call)
typedef struct {
    union { ack_t ack; alarm_packet_t alarm; };
    uint8_t mac[6];
} received_t;

static QueueHandle_t tx, rx;
static TaskHandle_t worker;

static atomic_bool online;
static atomic_uint alarms;
#if CONFIG_PARTICLE_PHYSIO
#define LOCAL_ROLE NODE_PHYSIO
typedef physio_packet_t uplink_t;
static QueueHandle_t raw_tx;
static atomic_uint reports_sent,raw_sent,paired_sent;

void telemetry_counts(unsigned *reports,unsigned *waves,unsigned *paired)
{
    *reports=atomic_load(&reports_sent);
    *waves=atomic_load(&raw_sent);
    *paired=atomic_load(&paired_sent);
}
#else
#define LOCAL_ROLE NODE_ENV
typedef frame_t uplink_t;
static atomic_bool local_smoke;
#endif

uint16_t telemetry_alarms(void)
{
    uint16_t flags=atomic_load(&alarms);
#if !CONFIG_PARTICLE_PHYSIO
    if (!telemetry_gateway_online() && atomic_load(&local_smoke)) flags|=ALARM_SMOKE;
#endif
    return flags;
}

bool telemetry_gateway_online(void)
{
    return atomic_load(&online);
}

static void receive_cb(const esp_now_recv_info_t *info, const uint8_t *bytes, int len)
{
    if (!info || !bytes) return;
    received_t msg = {0};
    if (len != sizeof(ack_t)) return;
    memcpy(&msg.ack, bytes, sizeof msg.ack);
    const struct FrameHeader *h = &msg.ack.header;
    if (h->src_id != NODE_GATEWAY || h->dst_id != LOCAL_ROLE ||
        h->len != sizeof(struct AckData) ||
        (h->type != MSG_ACK && h->type != MSG_ALARM && h->type != MSG_CLEAR)) return;
    memcpy(msg.mac, info->src_addr, sizeof msg.mac);
    xQueueSend(rx, &msg, 0);
}

static void sent_cb(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    xTaskNotify(worker, status == ESP_NOW_SEND_SUCCESS ? 1 : 2, eSetValueWithOverwrite);
}

static void radio_task(void *arg)
{
    bool pending = false, awaiting = false;
    uint16_t last_seq = (uint16_t)esp_random();
    bool first = true, have_revision = false;
    uint16_t revision = 0;
    ack_t confirmation = {0};
#if CONFIG_PARTICLE_PHYSIO
    physio_raw_t raw;
    uint8_t sending=0,valid=0;
#else
    bool send_env=false;
    env_packet_t environment = {0};
    environment.header.src_id = LOCAL_ROLE;
    environment.header.type = MSG_ENV;
    environment.header.len = sizeof environment.data;
    environment.data.temperature = environment.data.humidity = NAN;
    environment.data.gas = environment.data.light = NAN;
#endif
    uint8_t gateway[6] = {0};
    uint8_t request = MSG_HELLO;
    TickType_t sent_at = 0, ack_at = 0, queued_at = 0;
    for (;;) {
        if (telemetry_gateway_online() &&
            xTaskGetTickCount() - ack_at >= pdMS_TO_TICKS(3000)) {
            atomic_store(&online, false);
            awaiting = false;
            first = true;
            have_revision = false;
            confirmation.header.type = 0;
#if !CONFIG_PARTICLE_PHYSIO
            send_env = false;
#endif
            esp_now_del_peer(gateway);
            ESP_LOGW(TAG, "Gateway offline, registering again");
        }
        received_t msg;
        // At 20 Hz each 50 ms batch needs two TX slots plus room for control.
        if (xQueueReceive(rx, &msg, pdMS_TO_TICKS(10))) {
            TickType_t now = xTaskGetTickCount();
            if (msg.ack.header.type != MSG_ACK) {
                if (!telemetry_gateway_online() || memcmp(gateway,msg.mac,6)) continue;
                const alarm_packet_t *a=&msg.alarm;
                if (!have_revision || (int16_t)(a->header.seq-revision)>0) {
                    have_revision=true;
                    revision=a->header.seq;
                    atomic_store(&alarms,a->header.type==MSG_CLEAR?0:a->data.flags);
                    ESP_LOGI(TAG, "Alarm flags=%u", (unsigned)telemetry_alarms());
                }
                confirmation.header.src_id=LOCAL_ROLE;
                confirmation.header.type=MSG_ACK;
                confirmation.header.seq=confirmation.data.seq=a->header.seq;
                confirmation.header.len=sizeof confirmation.data;
                confirmation.data.type=a->header.type;
            } else if (awaiting && !msg.ack.data.result && msg.ack.data.seq == last_seq && msg.ack.data.type == request &&
                now - sent_at < pdMS_TO_TICKS(1000)) {
                if (request == MSG_HELLO) {
                    if (CONFIG_PARTICLE_GATEWAY_MAC[0]) {
                        char addr[18];
                        snprintf(addr, sizeof addr, MACSTR, MAC2STR(msg.mac));
                        if (strcasecmp(addr, CONFIG_PARTICLE_GATEWAY_MAC)) continue;
                    }
                    if (radio_add_peer(msg.mac) != ESP_OK) continue;
                    memcpy(gateway, msg.mac, sizeof gateway);
                    atomic_store(&online, true);
                    ESP_LOGI(TAG, "Registered gateway: " MACSTR " HELLO ACK seq=%u",
                             MAC2STR(gateway), last_seq);
                } else if (memcmp(msg.mac, gateway, sizeof gateway)) continue;
                awaiting = false;
                ack_at = now;
            }
        }
        uint32_t result;
        if (pending && xTaskNotifyWait(0, UINT32_MAX, &result, 0)) {
            pending = false;
            if (result != 1) ESP_LOGW(TAG, "Send failed");
#if CONFIG_PARTICLE_PHYSIO
            // Link-layer delivery only. No per-frame application ACK is required.
            if (result==1 && sending==MSG_PHYSIO) {
                atomic_fetch_add(&reports_sent,1);
                if ((valid&3)==3) atomic_fetch_add(&paired_sent,1);
            } else if (result==1 && sending==MSG_PHYSIO_RAW) {
                atomic_fetch_add(&raw_sent,1);
            }
#endif
        }
        uplink_t frame;
        TickType_t now = xTaskGetTickCount();
        if (pending) {
            // A lost TX completion must not block HELLO and heartbeat retries.
            if (now - queued_at < pdMS_TO_TICKS(500)) continue;
            ESP_LOGW(TAG, "TX completion timeout");
            pending = false;
        }
        queued_at = now;
#if CONFIG_PARTICLE_PHYSIO
        sending=0;
#endif
        if (confirmation.header.type) {
            pending=esp_now_send(gateway,(const uint8_t *)&confirmation,sizeof confirmation)==ESP_OK;
            confirmation.header.type=0;
        } else if (first || now - sent_at >= pdMS_TO_TICKS(1000)) {
            first = false;
            sent_at = now;
            heartbeat_t beat;
            memset(&beat, 0, sizeof beat);
            beat.header.src_id = LOCAL_ROLE;
            beat.header.dst_id = NODE_GATEWAY;
            request = telemetry_gateway_online() ? MSG_HEARTBEAT : MSG_HELLO;
            beat.header.type = request;
            beat.header.seq = ++last_seq;
            if (request == MSG_HELLO) {
                ESP_LOGI(TAG, "Registering HELLO seq=%u", last_seq);
                pending = radio_broadcast(&beat.header, sizeof beat.header) == ESP_OK;
            } else {
                beat.header.len = sizeof beat.data;
                beat.data.uptime = pdTICKS_TO_MS(now);
                pending = esp_now_send(gateway, (const uint8_t *)&beat, sizeof beat) == ESP_OK;
            }
            awaiting = pending;
            if (!pending) ESP_LOGW(TAG, "Control send failed");
#if CONFIG_PARTICLE_PHYSIO
        } else if (telemetry_gateway_online() && xQueueReceive(tx,&frame,0)) {
            sending=MSG_PHYSIO;
            valid=frame.data.valid;
            pending=esp_now_send(gateway,(uint8_t *)&frame,sizeof frame)==ESP_OK;
            if (!pending) ESP_LOGW(TAG,"Physio send rejected");
        } else if (telemetry_gateway_online() && xQueueReceive(raw_tx,&raw,0)) {
            sending=MSG_PHYSIO_RAW;
            pending=esp_now_send(gateway,(uint8_t *)&raw,sizeof raw)==ESP_OK;
            if (!pending) ESP_LOGW(TAG,"Raw send rejected");
#else
        } else if (send_env) {
            pending=esp_now_send(gateway,(const uint8_t *)&environment,sizeof environment)==ESP_OK;
            send_env=false;
        } else if (telemetry_gateway_online() && xQueueReceive(tx, &frame, 0)) {
            esp_err_t err = esp_now_send(gateway, (const uint8_t *)&frame, sizeof frame);
            pending = err == ESP_OK;
            environment.header.seq++;
            environment.data.alarm=0;
#if CONFIG_PARTICLE_IR_LIMIT > 0
            if (frame.valid && frame.ir>=CONFIG_PARTICLE_IR_LIMIT)
                environment.data.alarm=ALARM_SMOKE;
#endif
            send_env=true;
            if (!pending) ESP_LOGW(TAG, "Send: %s", esp_err_to_name(err));
#endif
        }
    }
}

esp_err_t telemetry_start(void)
{
    TRY(radio_init());
#if CONFIG_PARTICLE_PHYSIO
    raw_tx=xQueueCreate(1,sizeof(physio_raw_t));
    if (!raw_tx) return ESP_ERR_NO_MEM;
#endif
    tx = xQueueCreate(1, sizeof(uplink_t));
    rx = xQueueCreate(12, sizeof(received_t));
    if (!tx || !rx) return ESP_ERR_NO_MEM;
    TRY(esp_now_register_recv_cb(receive_cb));
    TRY(esp_now_register_send_cb(sent_cb));
    if (xTaskCreate(radio_task, "espnow_io", 4096, NULL, 3, &worker) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "Broadcast on channel %d", CONFIG_PARTICLE_CHANNEL);
    return ESP_OK;
}

#if CONFIG_PARTICLE_PHYSIO
void telemetry_physio(const struct PhysioData *data,const physio_raw_t *raw)
{
    if (!worker) return;
    static uint16_t seq;
    physio_packet_t report={0};
    report.header.src_id=NODE_PHYSIO;
    report.header.seq=++seq;
    report.header.type=MSG_PHYSIO;
    report.header.len=sizeof report.data;
    report.data=*data;
    physio_raw_t wave=*raw;
    wave.header=report.header;
    wave.header.type=MSG_PHYSIO_RAW;
    wave.header.len=sizeof wave-sizeof wave.header;
    xQueueOverwrite(tx,&report);
    xQueueOverwrite(raw_tx,&wave);
}
#else
void telemetry_publish(uint32_t sequence, const smoke_sample_t *sample, smoke_index_t index)
{
    static smoke_alarm_t smoke;
    static uint32_t previous;
    if (sequence-previous!=20) smoke.streak=0;
    previous=sequence;
    bool active=smoke_alarm_update(&smoke,SMOKE_DEFAULT_LIMIT,
                                   sample && index.state==INDEX_READY,index.value);
    if (atomic_exchange(&local_smoke,active)!=active && !telemetry_gateway_online())
        ESP_LOGW(TAG,"Offline smoke alarm=%u, index=%u",active,index.value);
    if (!worker) return;
    frame_t f = {.magic = {'S','M','2'}, .seq = sequence, .valid = sample != NULL};
#if CONFIG_PARTICLE_DEMO
    f.magic[1] = 'D'; // SD2 distinguishes synthetic data from SM2 measurements.
#endif
    if (sample) {
        f.index = index;
        f.red = sample->red;
        f.ir = sample->ir;
        f.green = sample->green;
    }
    xQueueOverwrite(tx, &f);
}
#endif
