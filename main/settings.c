#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "gateway.h"
#include "esp_random.h"
#include "driver/uart.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static QueueHandle_t commands;
static SemaphoreHandle_t lock;
static char snapshot[480];
static atomic_uint pin;
static atomic_int connection = BLE_HS_CONN_HANDLE_NONE;
static atomic_bool authenticated;
static uint8_t addr_type;
static const ble_uuid128_t service_uuid = BLE_UUID128_INIT(
    0x71,0x64,0x26,0x27,0x44,0x01,0x08,0x9b,0xc4,0x4e,0x89,0x1f,0x10,0x00,0xca,0xfa);
static const ble_uuid128_t config_uuid = BLE_UUID128_INIT(
    0x71,0x64,0x26,0x27,0x44,0x01,0x08,0x9b,0xc4,0x4e,0x89,0x1f,0x11,0x00,0xca,0xfa);

unsigned settings_pin(void) { return atomic_load(&pin); }
bool settings_next(setting_t *cmd) { return xQueueReceive(commands,cmd,0)==pdTRUE; }
bool settings_request(setting_t cmd) { return xQueueSend(commands,&cmd,0)==pdTRUE; }

void settings_snapshot(const registry_t *r)
{
    char buf[480];
    int len=snprintf(buf,sizeof buf,"@GW %u %u",r->limit,r->alarms);
    for (unsigned i=0;i<r->count;i++) {
        const node_t *n=&r->nodes[i];
        len+=snprintf(buf+len,sizeof buf-len," %02x%02x%02x%02x%02x%02x,%u,%u,%u,%u",
                      n->mac[0],n->mac[1],n->mac[2],n->mac[3],n->mac[4],n->mac[5],
                      n->type,n->approved,n->online,n->alarm|n->threshold_alarm);
    }
    xSemaphoreTake(lock,portMAX_DELAY);
    memcpy(snapshot,buf,len+1);
    xSemaphoreGive(lock);
}

static bool parse(const char *s)
{
    setting_t cmd={.action=s[0]};
    if (*s=='T') {
        char *end;
        long v=strtol(s+1,&end,10);
        if (end==s+1 || *end || v<0 || v>100) return false;
        cmd.limit=v;
    } else {
        if ((*s!='A' && *s!='R') || strlen(s)!=14 || (s[1]!='1' && s[1]!='2')) return false;
        cmd.type=s[1]-'0';
        for (int i=0;i<6;i++) {
            unsigned byte;
            if (sscanf(s+2+i*2,"%2x",&byte)!=1) return false;
            cmd.mac[i]=byte;
        }
    }
    return settings_request(cmd);
}

static void usb_task(void *arg)
{
    char line[32];
    size_t len=0;
    for (;;) {
        uint8_t ch;
        if (uart_read_bytes(UART_NUM_0,&ch,1,portMAX_DELAY)!=1) continue;
        if (ch=='\r') continue;
        if (ch!='\n') {
            if (len<sizeof line-1) line[len++]=ch;
            continue;
        }
        line[len]=0;
        len=0;
        if (settings_pin()) continue;
        if (!strcmp(line,"?")) {
            xSemaphoreTake(lock,portMAX_DELAY);
            puts(snapshot);
            xSemaphoreGive(lock);
        } else if (!parse(line)) puts("@ERR invalid");
    }
}

static int access_config(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg)
{
    if (!settings_pin() || conn!=connection) return BLE_ATT_ERR_UNLIKELY;
    if (ctx->op==BLE_GATT_ACCESS_OP_READ_CHR) {
        if (!authenticated) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        xSemaphoreTake(lock,portMAX_DELAY);
        int rc=os_mbuf_append(ctx->om,snapshot,strlen(snapshot));
        xSemaphoreGive(lock);
        return rc?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    char data[21]={0};
    uint16_t n=OS_MBUF_PKTLEN(ctx->om);
    if (!n || n>20 || os_mbuf_copydata(ctx->om,0,n,data)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (data[0]=='P') {
        char expected[10];
        snprintf(expected,sizeof expected,"P%06u",settings_pin());
        authenticated=!strcmp(data,expected);
        if (!authenticated) {
            ble_gap_terminate(conn,BLE_ERR_REM_USER_CONN_TERM);
            return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
        }
        return 0;
    }
    return authenticated && parse(data)?0:BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def services[]={
    {.type=BLE_GATT_SVC_TYPE_PRIMARY,.uuid=&service_uuid.u,
     .characteristics=(struct ble_gatt_chr_def[]){
        {.uuid=&config_uuid.u,.access_cb=access_config,.flags=BLE_GATT_CHR_F_READ|BLE_GATT_CHR_F_WRITE},
        {0}}},
    {0}
};
static void advertise(void);
static int gap_event(struct ble_gap_event *e,void *arg)
{
    if (e->type==BLE_GAP_EVENT_CONNECT && !e->connect.status) {
        authenticated=false;
        connection=e->connect.conn_handle;
    } else if (e->type==BLE_GAP_EVENT_DISCONNECT || e->type==BLE_GAP_EVENT_CONNECT) {
        authenticated=false;
        connection=BLE_HS_CONN_HANDLE_NONE;
        advertise();
    }
    return 0;
}

static void advertise(void)
{
    if (!settings_pin() || !ble_hs_synced()) return;
    if (ble_hs_id_infer_auto(0,&addr_type)) return;
    struct ble_hs_adv_fields fields={
        .flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128=(ble_uuid128_t *)&service_uuid,.num_uuids128=1,.uuids128_is_complete=1,
        .name=(uint8_t *)"SC-Hub",.name_len=6,.name_is_complete=1,
    };
    struct ble_gap_adv_params params={.conn_mode=BLE_GAP_CONN_MODE_UND,.disc_mode=BLE_GAP_DISC_MODE_GEN};
    if (ble_gap_adv_set_fields(&fields) ||
        ble_gap_adv_start(addr_type,NULL,BLE_HS_FOREVER,&params,gap_event,NULL))
        puts("@ERR BLE advertising");
}

void settings_toggle(void)
{
    if (settings_pin()) {
        pin=0;
        authenticated=false;
        ble_gap_adv_stop();
        if (connection!=BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(connection,BLE_ERR_REM_USER_CONN_TERM);
    } else {
        pin=100000+esp_random()%900000;
        advertise();
    }
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void settings_start(void)
{
    commands=xQueueCreate(8,sizeof(setting_t));
    lock=xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(commands && lock ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0,1024,0,0,NULL,0));
    ESP_ERROR_CHECK(xTaskCreate(usb_task,"settings_usb",4096,NULL,3,NULL)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(nimble_port_init());
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set("SC-Hub"));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
    ble_hs_cfg.sync_cb=advertise;
    nimble_port_freertos_init(host_task);
}
