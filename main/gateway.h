#pragma once
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "wire.h"
#include "smoke_alarm.h"

#define NODE_LIMIT 12
#define HISTORY_LENGTH 151
typedef struct {
    uint8_t mac[6], type;
    bool online, received;
    uint8_t requested_role;
    TickType_t requested_at;
    bool approved, event_seen, notify;
    smoke_alarm_t smoke;
    uint16_t alarm, threshold_alarm, event_seq;
    TickType_t retry, last_env;
    bool have_env;
    struct PhysioData physio;
    TickType_t raw_at;
    bool have_raw;
    physio_raw_t raw;
    struct EnvData environment;
    TickType_t last_seen, last_data;
    uint32_t uptime;
    frame_t sample;
    uint8_t history[HISTORY_LENGTH]; // 5 Hz, 30 seconds, 255 marks a gap
} node_t;

typedef struct {
    node_t nodes[NODE_LIMIT];
    unsigned count;
    uint16_t alarms;
    uint8_t limit;
} registry_t;

void gateway_ui_start(void);
void gateway_ui_publish(const registry_t *snapshot);

typedef struct {
    char action;
    uint8_t mac[6], type, limit;
} setting_t;
void settings_start(void);
void settings_snapshot(const registry_t *r);
bool settings_next(setting_t *cmd);
bool settings_request(setting_t cmd);
void settings_toggle(void);
unsigned settings_pin(void);
