#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "radio.h"
#include "gateway.h"
#include "display.h"
#if !CONFIG_PARTICLE_ESPNOW
#error "Gateway requires ESP-NOW"
#endif

typedef struct {
    uint8_t mac[6], type;
    union {
        struct FrameHeader h;
        heartbeat_t beat;
        ack_t ack;
        alarm_packet_t alarm;
        env_packet_t env;
        physio_packet_t physio;
        physio_raw_t raw;
        legacy_physio_raw_t legacy;
        frame_t sample;
    };
} incoming_t;

static QueueHandle_t inbox;
static registry_t registry;
static nvs_handle_t store;
static uint16_t revision;

static void receive_cb(const esp_now_recv_info_t *info,const uint8_t *bytes,int len)
{
    if (!info || !bytes || len<8 || len>sizeof(legacy_physio_raw_t)) return;
    incoming_t m={0};
    memcpy(m.mac,info->src_addr,6);
    memcpy(&m.legacy,bytes,len);
    if ((len==24 && (!memcmp(bytes,"SM2",3) || !memcmp(bytes,"SD2",3))) ||
        (len==20 && (!memcmp(bytes,"SM1",3) || !memcmp(bytes,"SD1",3)))) {
        const frame_t *s=&m.sample;
        if (s->valid>1 || (s->red|s->ir|s->green)>0x3ffff ||
            s->index.state>INDEX_READY || s->index.value>100 || s->index.trend>TREND_FALLING) return;
    } else {
        if (m.h.dst_id!=NODE_GATEWAY || (m.h.src_id!=NODE_ENV && m.h.src_id!=NODE_PHYSIO) ||
            m.h.len!=len-sizeof m.h) return;
        m.type=m.h.type;
        switch (m.type) {
        case MSG_HELLO: if (m.h.len) return; break;
        case MSG_HEARTBEAT: if (len!=sizeof(heartbeat_t)) return; break;
        case MSG_ENV: if (len!=sizeof(env_packet_t) || m.h.src_id!=NODE_ENV) return; break;
        case MSG_PHYSIO: if (len!=sizeof(physio_packet_t) || m.h.src_id!=NODE_PHYSIO) return; break;
        case MSG_PHYSIO_RAW: {
            bool legacy=len==sizeof(legacy_physio_raw_t);
            if ((!legacy && len!=sizeof(physio_raw_t)) || m.h.src_id!=NODE_PHYSIO ||
                (m.raw.red|m.raw.ir)>0x3ffff ||
                ((legacy?m.legacy.flags:m.raw.flags)&~7)) return;
            const uint16_t *ecg=legacy?m.legacy.ecg:m.raw.ecg;
            int count=legacy?LEGACY_ECG_COUNT:ECG_COUNT;
            for (int j=0;j<count;j++)
                if (ecg[j]!=ECG_GAP && ecg[j]>4095) return;
            break;
        }
        case MSG_ACK: if (len!=sizeof(ack_t)) return; break;
        case MSG_ALARM: case MSG_CLEAR:
            if (len!=sizeof(alarm_packet_t) || m.alarm.data.source!=m.h.src_id) return;
            break;
        default: return;
        }
    }
    xQueueSend(inbox,&m,0);
}

static node_t *lookup(const uint8_t *mac)
{
    for (unsigned i=0;i<registry.count;i++)
        if (!memcmp(registry.nodes[i].mac,mac,6)) return &registry.nodes[i];
    return NULL;
}

static node_t *add(const uint8_t *mac,uint8_t type)
{
    node_t *n=NULL;
    if (registry.count<NODE_LIMIT) n=&registry.nodes[registry.count++];
    else {
        // Only expired, unapproved requests may be replaced.
        for (unsigned i=0;i<NODE_LIMIT;i++) {
            node_t *old=&registry.nodes[i];
            if (!old->approved && xTaskGetTickCount()-old->last_seen>pdMS_TO_TICKS(10000)) {
                n=old;
                break;
            }
        }
        if (!n) return NULL;
    }
    memset(n,0,sizeof *n);
    memcpy(n->mac,mac,6);
    n->type=type;
    memset(n->history,255,sizeof n->history);
    return n;
}

typedef struct {
    uint8_t limit,count;
    struct { uint8_t mac[6],type; } peers[NODE_LIMIT];
} saved_t;

static void load(void)
{
    ESP_ERROR_CHECK(nvs_open("hub",NVS_READWRITE,&store));
    registry.limit=SMOKE_DEFAULT_LIMIT;
    saved_t s;
    size_t size=sizeof s;
    esp_err_t err=nvs_get_blob(store,"hub_v2",&s,&size);
    bool legacy=err==ESP_ERR_NVS_NOT_FOUND;
    if (legacy) {
        size=sizeof s;
        err=nvs_get_blob(store,"approved",&s,&size);
    }
    if (err==ESP_ERR_NVS_NOT_FOUND) return;
    ESP_ERROR_CHECK(err);
    if (size!=sizeof s || s.count>NODE_LIMIT || s.limit>100) return;
    if (!legacy || s.limit) registry.limit=s.limit;
    for (unsigned i=0;i<s.count;i++) {
        node_t *n=add(s.peers[i].mac,s.peers[i].type);
        n->approved=true;
    }
}

static bool save(void)
{
    saved_t s={.limit=registry.limit};
    for (unsigned i=0;i<registry.count;i++) {
        node_t *n=&registry.nodes[i];
        if (!n->approved) continue;
        memcpy(s.peers[s.count].mac,n->mac,6);
        s.peers[s.count++].type=n->type;
    }
    return nvs_set_blob(store,"hub_v2",&s,sizeof s)==ESP_OK && nvs_commit(store)==ESP_OK;
}

static void command(setting_t cmd)
{
    if (cmd.action=='T') {
        uint8_t old=registry.limit;
        registry.limit=cmd.limit;
        if (!save()) registry.limit=old;
        if (old!=registry.limit) {
            for (unsigned i=0;i<registry.count;i++) {
                node_t *n=&registry.nodes[i];
                n->smoke.streak=0;
                if (!registry.limit) {
                    n->smoke=(smoke_alarm_t){0};
                    n->threshold_alarm=0;
                }
            }
        }
        return;
    }
    node_t *n=lookup(cmd.mac);
    if (!n || n->type!=cmd.type) return;
    bool old=n->approved;
    n->approved=cmd.action=='A';
    if (!save()) {
        n->approved=old;
        ESP_LOGE("hub","NVS write failed");
        return;
    }
    if (!n->approved) {
        if (n->online) esp_now_del_peer(n->mac);
        memset(n,0,sizeof *n);
        memcpy(n->mac,cmd.mac,6);
        n->type=cmd.type;
        n->last_seen=xTaskGetTickCount();
    }
}

static void acknowledge(node_t *n,const struct FrameHeader *h)
{
    ack_t ack={0};
    ack.header.dst_id=n->type;
    ack.header.type=MSG_ACK;
    ack.header.seq=ack.data.seq=h->seq;
    ack.header.len=sizeof ack.data;
    ack.data.type=h->type;
    esp_now_send(n->mac,(const uint8_t *)&ack,sizeof ack);
}

static void sample(node_t *node,const frame_t *f,TickType_t now)
{
    // Keep history for every node, including those not currently visible.
    uint32_t step = (f->seq - node->sample.seq) / 20;
    if (!node->received || !f->valid || step >= HISTORY_LENGTH) {
        memset(node->history, 255, sizeof node->history);
    } else if (step) {
        memmove(node->history, node->history + step, HISTORY_LENGTH - step);
        memset(node->history + HISTORY_LENGTH - step, 255, step);
    }
    node->history[HISTORY_LENGTH - 1] = f->valid && f->index.state == INDEX_READY
                                         ? f->index.value : 255;
    if (!node->received || f->seq!=node->sample.seq) {
        if (!node->received || f->seq-node->sample.seq!=20 ||
            now-node->last_data>pdMS_TO_TICKS(500)) node->smoke.streak=0;
        bool valid=f->valid && f->index.state==INDEX_READY;
        node->threshold_alarm=smoke_alarm_update(&node->smoke,registry.limit,valid,
                                                 f->index.value)?ALARM_SMOKE:0;
    }
    node->sample = *f;
    node->received = true;
    node->last_data = now;
    printf(MACSTR ",%" PRIu32 ",%u,%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%s,%u,%u,%u\n",
           MAC2STR(node->mac), f->seq, f->valid, f->red, f->ir, f->green,
           f->magic[1] == 'D' ? "DEMO" : "MAX30105",
           f->index.state, f->index.value, f->index.trend);
}

static void process(const incoming_t *m,TickType_t now)
{
    node_t *n=lookup(m->mac);
    if (m->type==MSG_HELLO) {
        if (!n) n=add(m->mac,m->h.src_id);
        if (!n) {
            ESP_LOGW("gateway","Registry full, HELLO " MACSTR,MAC2STR(m->mac));
            return;
        }
        if (m->h.src_id!=n->type) {
            if (n->approved) {
                if (!n->requested_role)
                    ESP_LOGW("gateway","Role conflict " MACSTR " approved=%u requested=%u",
                             MAC2STR(n->mac),n->type,m->h.src_id);
                n->requested_role=m->h.src_id;
                n->requested_at=now;
                return;
            }
            n->type=m->h.src_id;
        }
        n->last_seen=now;
        if (!n->approved) return;
        esp_err_t peer=radio_add_peer(n->mac);
        if (peer!=ESP_OK) {
            ESP_LOGW("gateway","Add peer " MACSTR " failed: %s",MAC2STR(n->mac),esp_err_to_name(peer));
            return;
        }
        n->online=true;
        n->event_seen=false;
        n->have_env=false;
        n->have_raw=false;
        if (n->type==NODE_PHYSIO) memset(n->history,255,sizeof n->history);
        n->received=false;
        n->notify=true;
        n->retry=0;
        ESP_LOGI("gateway","Registered " MACSTR,MAC2STR(n->mac));
    }
    if (!n || !n->approved || !n->online ||
        (m->type ? m->h.src_id!=n->type : n->type!=NODE_ENV)) return;
    switch (m->type) {
    case MSG_HELLO: case MSG_HEARTBEAT:
        n->last_seen=now;
        if (m->type==MSG_HEARTBEAT) n->uptime=m->beat.data.uptime;
        acknowledge(n,&m->h);
        break;
    case MSG_ENV:
        n->environment=m->env.data;
        n->last_env=now;
        n->have_env=true;
        n->alarm=n->environment.alarm;
        break;
    case MSG_PHYSIO_RAW: {
        uint16_t step=m->h.seq-n->raw.header.seq;
        if (n->have_raw && (step==0 || step>=0x8000)) break;
        bool legacy=m->h.len==sizeof(legacy_physio_raw_t)-sizeof m->h;
        unsigned count=legacy?LEGACY_ECG_COUNT:ECG_COUNT;
        const uint16_t *ecg=legacy?m->legacy.ecg:m->raw.ecg;
        unsigned shift=n->have_raw?step*count:HISTORY_LENGTH;
        if (shift>HISTORY_LENGTH) shift=HISTORY_LENGTH;
        memmove(n->history,n->history+shift,HISTORY_LENGTH-shift);
        memset(n->history+HISTORY_LENGTH-shift,255,shift);
        for (unsigned j=0;j<count;j++) {
            uint16_t v=ecg[j];
            if (v!=ECG_GAP) n->history[HISTORY_LENGTH-count+j]=v*254u/4095;
        }
        n->raw=(physio_raw_t){.header=m->h,.red=m->raw.red,.ir=m->raw.ir,
                             .flags=legacy?m->legacy.flags:m->raw.flags};
        memcpy(n->raw.ecg,ecg+count-ECG_COUNT,sizeof n->raw.ecg);
        n->raw_at=now;
        n->have_raw=true;
        break;
    }
    case MSG_PHYSIO:
        n->physio=m->physio.data;
        n->alarm=n->physio.alarm;
        n->received=true;
        n->last_data=now;
        break;
    case MSG_ALARM: case MSG_CLEAR:
        if (!n->event_seen || (int16_t)(m->h.seq-n->event_seq)>0) {
            n->event_seen=true;
            n->event_seq=m->h.seq;
            if (m->type==MSG_ALARM) n->alarm|=m->alarm.data.flags;
            else if (m->alarm.data.flags) n->alarm&=~m->alarm.data.flags;
            else n->alarm=0;
        }
        acknowledge(n,&m->h);
        break;
    case MSG_ACK:
        if (m->ack.data.seq==revision && !m->ack.data.result &&
            m->ack.data.type==(registry.alarms?MSG_ALARM:MSG_CLEAR)) n->notify=false;
        break;
    case 0: sample(n,&m->sample,now); break;
    }
}

static void distribute(TickType_t now)
{
    uint16_t flags=0;
    uint8_t source=0;
    for (unsigned i=0;i<registry.count;i++) {
        node_t *n=&registry.nodes[i];
        if (!n->approved) continue;
        if (n->requested_role && now-n->requested_at>=pdMS_TO_TICKS(5000))
            n->requested_role=0;
        if (n->online && now-n->last_seen>=pdMS_TO_TICKS(3000)) {
            n->online=false;
            esp_now_del_peer(n->mac);
        }
        if (n->alarm || n->threshold_alarm) {
            flags|=n->alarm|n->threshold_alarm;
            source=source && source!=n->type?NODE_ALL:n->type;
        }
    }
    bool changed=flags!=registry.alarms;
    if (changed) {
        ESP_LOGI("gateway","Alarm flags=%u, limit=%u",(unsigned)flags,registry.limit);
        registry.alarms=flags;
        revision++;
    }
    for (unsigned i=0;i<registry.count;i++) {
        node_t *n=&registry.nodes[i];
        if (!n->online) continue;
        if (changed) n->notify=true;
        if (!n->notify || (!changed && n->retry && now-n->retry<pdMS_TO_TICKS(500))) continue;
        alarm_packet_t out={0};
        out.header.dst_id=n->type;
        out.header.type=flags?MSG_ALARM:MSG_CLEAR;
        out.header.seq=revision;
        out.header.len=sizeof out.data;
        out.data.source=source;
        out.data.level=flags?1:0;
        out.data.flags=flags;
        esp_now_send(n->mac,(const uint8_t *)&out,sizeof out);
        n->retry=now;
    }
}

void app_main(void)
{
    display_init();
    inbox=xQueueCreate(32,sizeof(incoming_t));
    ESP_ERROR_CHECK(inbox?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(radio_init());
    load();
    settings_start();
    ESP_ERROR_CHECK(esp_now_register_recv_cb(receive_cb));
    gateway_ui_start();
    for (;;) {
        incoming_t m;
        bool received=xQueueReceive(inbox,&m,pdMS_TO_TICKS(50));
        TickType_t now=xTaskGetTickCount();
        setting_t cmd;
        while (settings_next(&cmd)) command(cmd);
        if (received) process(&m,now);
        distribute(now);
        settings_snapshot(&registry);
        gateway_ui_publish(&registry);
    }
}
