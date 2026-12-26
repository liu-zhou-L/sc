#pragma once
#include "procotol.h"
#include "smoke_index.h"

// Wire format v2: little-endian uint32 fields on ESP32-S3.
typedef struct {
    uint8_t magic[3], valid;
    uint32_t seq, red, ir, green;
    smoke_index_t index;
} frame_t;
_Static_assert(sizeof(frame_t) == 24, "Unexpected telemetry padding");

typedef struct {
    struct FrameHeader header;
    struct HeartbeatData data;
} heartbeat_t;

typedef struct {
    struct FrameHeader header;
    struct AckData data;
} ack_t;

_Static_assert(sizeof(heartbeat_t) == 16 && sizeof(ack_t) == 12, "Check protocol ABI");


typedef struct { struct FrameHeader header; struct EnvData data; } env_packet_t;
typedef struct { struct FrameHeader header; struct PhysioData data; } physio_packet_t;
typedef struct { struct FrameHeader header; struct AlarmData data; } alarm_packet_t;
_Static_assert(sizeof(env_packet_t)==28 && sizeof(physio_packet_t)==24 &&
               sizeof(alarm_packet_t)==12, "Unexpected wire layout");

enum { ECG_COUNT=5, ECG_GAP=0xffff, RAW_OPTICAL=1, RAW_LO_PLUS=2, RAW_LO_MINUS=4 };
typedef struct {
    struct FrameHeader header;
    uint32_t red,ir;
    uint16_t ecg[ECG_COUNT];
    uint8_t flags;
    uint8_t reserved[5];
} physio_raw_t;
_Static_assert(sizeof(physio_raw_t)==32,"Check raw physiology ABI");

// Previous 5 Hz nodes sent 20 samples per packet. Only gateways decode this layout.
enum { LEGACY_ECG_COUNT=20 };
typedef struct {
    struct FrameHeader header;
    uint32_t red,ir;
    uint16_t ecg[LEGACY_ECG_COUNT];
    uint8_t flags,reserved[3];
} legacy_physio_raw_t;
_Static_assert(sizeof(legacy_physio_raw_t)==60,"Check legacy raw physiology ABI");
