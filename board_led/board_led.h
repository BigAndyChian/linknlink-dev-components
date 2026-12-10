#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LED_RED,
    LED_GREEN,
    LED_BLUE,
    LED2_RED,
    LED2_GREEN,
    LED2_BLUE,
} LedId_t;

typedef enum {
    LED_OFF,
    LED_ON,
    LED_BLINK,
} LedStatus_t;

void LED_init(void);
bool LED_set(LedId_t led_id, LedStatus_t status, uint32_t blink_on_time_ms,
             uint32_t blink_off_time_ms, uint32_t blink_counts, bool new_status);
void LED_Process(void);
LedStatus_t LED_GetStatus(LedId_t led_id, uint32_t *blink_on_time,
                          uint32_t *blink_off_time, uint32_t *count);
void LED_set_enabled(bool enabled);
bool LED_is_enabled(void);

#ifdef __cplusplus
}
#endif
