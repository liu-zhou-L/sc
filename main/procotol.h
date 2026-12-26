#pragma once
#include <stdint.h>

enum NodeID : uint8_t
{
    NODE_GATEWAY = 0x00, // C组
    NODE_PHYSIO = 0x01,  // A组
    NODE_ENV = 0x02,     // B组
    NODE_ALL = 0xFF
};

enum MsgType : uint8_t
{
    MSG_HELLO = 0x01,
    MSG_HEARTBEAT = 0x02,

    MSG_PHYSIO = 0x10,
    MSG_ENV = 0x11,
    MSG_PHYSIO_RAW = 0x12,

    MSG_ALARM = 0x20,
    MSG_CLEAR = 0x21,

    MSG_ACK = 0x30
};

struct FrameHeader
{
    uint8_t src_id;
    uint8_t dst_id;
    uint8_t type;
    uint16_t seq;
    uint8_t len;
};

struct PhysioData
{
    float heart_rate;  // 心率 bpm
    float spo2;        // 血氧 %
    float temperature; // 体温 ℃

    uint8_t battery; // 电量 %
    uint8_t valid;   // 数据有效性
    uint16_t alarm;  // 报警标志位
};

struct EnvData
{
    float temperature; // 温度 ℃
    float humidity;    // 湿度 %
    float gas;         // 气体检测值
    float light;       // 光照 lux

    uint16_t alarm; // 报警标志位
};

struct HeartbeatData
{
    uint32_t uptime; // 运行时间 ms
    uint8_t status;  // 设备运行状态
};

struct AlarmData
{
    uint8_t source; // 报警来源
    uint8_t level;  // 报警等级
    uint16_t flags; // 报警类型
};

struct AckData
{
    uint16_t seq;   // 被确认的帧序号
    uint8_t type;   // 被确认的消息类型
    uint8_t result; // 0表示成功
};
enum AlarmFlags {
    ALARM_FALL = 1, ALARM_HIGH_HR = 2, ALARM_LOW_HR = 4,
    ALARM_ELECTRODE = 8, ALARM_BATTERY = 16, ALARM_SOS = 32,
    ALARM_SMOKE = 256
};
