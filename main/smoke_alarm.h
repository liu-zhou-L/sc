#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { SMOKE_DEFAULT_LIMIT = 30 };
typedef struct {
    uint8_t streak;
    bool active;
} smoke_alarm_t;

// Call once per new 5 Hz reading. A gap interrupts a streak, never clears an alarm.
static inline bool smoke_alarm_update(smoke_alarm_t *a, uint8_t limit, bool valid, uint8_t value)
{
    if (!limit) {
        *a = (smoke_alarm_t){0};
        return false;
    }
    unsigned clear = limit > 5 ? limit - 5 : 0;
    if (!valid || (a->active ? value > clear : value < limit)) {
        a->streak = 0;
    } else if (++a->streak >= (a->active ? 5 : 3)) {
        a->active = !a->active;
        a->streak = 0;
    }
    return a->active;
}
