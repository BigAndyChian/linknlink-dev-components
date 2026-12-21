#include "board_led.h"

#include <stddef.h>

#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

typedef struct {
    LedId_t id;
    gpio_num_t pin;
    LedStatus_t last_status;
    LedStatus_t status;
    uint32_t on_ms;
    uint32_t off_ms;
    uint64_t elapsed_ms;
    uint32_t target_count;
    uint32_t count;
    int64_t last_tick_us;
    bool current_on;
} led_state_t;

/* Standard emotion_ultra has a single physical RGB LED (GPIO35/36/37).
 * LED2_* aliases map to the same 3 physical channels so shared components
 * (ir_app, url_ota, network_status) never drive conflicting GPIO states. */
static led_state_t s_leds[3] = {
    {.id = LED_RED, .pin = BOARD_PIN_LED_RED, .last_status = LED_OFF, .status = LED_OFF},
    {.id = LED_GREEN, .pin = BOARD_PIN_LED_GREEN, .last_status = LED_OFF, .status = LED_OFF},
    {.id = LED_BLUE, .pin = BOARD_PIN_LED_BLUE, .last_status = LED_OFF, .status = LED_OFF},
};
static bool s_led_enabled = true;
static portMUX_TYPE s_led_lock = portMUX_INITIALIZER_UNLOCKED;

static led_state_t *find_led(LedId_t id)
{
    switch (id) {
    case LED_RED:
    case LED2_RED:
        return &s_leds[0];
    case LED_GREEN:
    case LED2_GREEN:
        return &s_leds[1];
    case LED_BLUE:
    case LED2_BLUE:
        return &s_leds[2];
    default:
        return NULL;
    }
}

static void write_level(led_state_t *led, bool on)
{
    led->current_on = on;
    const bool effective_on = s_led_enabled && on;
#if defined(BOARD_PIN_LED_ACTIVE_LEVEL) && (BOARD_PIN_LED_ACTIVE_LEVEL == 1)
    (void) gpio_set_level(led->pin, effective_on ? 1 : 0);
#else
    (void) gpio_set_level(led->pin, effective_on ? 0 : 1);
#endif
}

void LED_set_enabled(bool enabled)
{
    taskENTER_CRITICAL(&s_led_lock);
    s_led_enabled = enabled;
    for (size_t i = 0; i < sizeof(s_leds) / sizeof(s_leds[0]); ++i) {
        write_level(&s_leds[i], s_leds[i].current_on);
    }
    taskEXIT_CRITICAL(&s_led_lock);
}

bool LED_is_enabled(void)
{
    taskENTER_CRITICAL(&s_led_lock);
    const bool enabled = s_led_enabled;
    taskEXIT_CRITICAL(&s_led_lock);
    return enabled;
}

void LED_init(void)
{
    taskENTER_CRITICAL(&s_led_lock);
    const int64_t now_us = esp_timer_get_time();
    for (size_t i = 0; i < sizeof(s_leds) / sizeof(s_leds[0]); ++i) {
        s_leds[i].last_status = LED_OFF;
        s_leds[i].status = LED_OFF;
        s_leds[i].on_ms = 0;
        s_leds[i].off_ms = 0;
        s_leds[i].elapsed_ms = 0;
        s_leds[i].target_count = 0;
        s_leds[i].count = 0;
        s_leds[i].last_tick_us = now_us;
        s_leds[i].current_on = false;
        gpio_reset_pin(s_leds[i].pin);
        gpio_set_direction(s_leds[i].pin, GPIO_MODE_OUTPUT);
        write_level(&s_leds[i], false);
    }
    taskEXIT_CRITICAL(&s_led_lock);
}

bool LED_set(LedId_t id, LedStatus_t status, uint32_t blink_on_time_ms,
             uint32_t blink_off_time_ms, uint32_t blink_counts, bool new_status)
{
    taskENTER_CRITICAL(&s_led_lock);
    led_state_t *led = find_led(id);
    if (led == NULL) {
        taskEXIT_CRITICAL(&s_led_lock);
        return false;
    }
    if (status == LED_OFF || status == LED_ON) {
        if (!new_status && led->status == status) {
            taskEXIT_CRITICAL(&s_led_lock);
            return true;
        }
        led->status = status;
        led->last_status = status;
        led->elapsed_ms = 0;
        led->count = 0;
        led->target_count = 0;
        write_level(led, status == LED_ON);
        taskEXIT_CRITICAL(&s_led_lock);
        return true;
    }
    if (status != LED_BLINK || (blink_on_time_ms == 0 && blink_off_time_ms == 0)) {
        taskEXIT_CRITICAL(&s_led_lock);
        return false;
    }
    const uint32_t clamped_on = blink_on_time_ms < 20 ? 20 : blink_on_time_ms;
    const uint32_t clamped_off = blink_off_time_ms < 20 ? 20 : blink_off_time_ms;
    if (!new_status && led->status == LED_BLINK && led->on_ms == clamped_on &&
        led->off_ms == clamped_off && led->target_count == blink_counts) {
        taskEXIT_CRITICAL(&s_led_lock);
        return true;
    }
    led->status = LED_BLINK;
    led->on_ms = clamped_on;
    led->off_ms = clamped_off;
    led->target_count = blink_counts;
    led->elapsed_ms = 0;
    led->count = 0;
    led->last_tick_us = esp_timer_get_time();
    write_level(led, blink_counts != UINT32_MAX);
    taskEXIT_CRITICAL(&s_led_lock);
    return true;
}

void LED_Process(void)
{
    taskENTER_CRITICAL(&s_led_lock);
    const int64_t now_us = esp_timer_get_time();

    for (size_t i = 0; i < sizeof(s_leds) / sizeof(s_leds[0]); ++i) {
        led_state_t *led = &s_leds[i];
        if (led->status != LED_BLINK) {
            continue;
        }
        if (led->last_tick_us == 0 || now_us < led->last_tick_us) {
            led->last_tick_us = now_us;
            continue;
        }
        const uint32_t delta_ms = (uint32_t) ((now_us - led->last_tick_us) / 1000);
        if (delta_ms == 0) {
            continue;
        }
        led->last_tick_us += (int64_t) delta_ms * 1000;
        const uint64_t period_ms = (uint64_t) led->on_ms + led->off_ms;
        const uint64_t elapsed_ms = (uint64_t) led->elapsed_ms + delta_ms;
        const uint64_t completed_periods = elapsed_ms / period_ms;
        led->elapsed_ms = elapsed_ms % period_ms;

        if (led->target_count != 0 && led->target_count != UINT32_MAX &&
            completed_periods >= led->target_count - led->count) {
            led->status = led->last_status;
            led->on_ms = 0;
            led->off_ms = 0;
            led->elapsed_ms = 0;
            led->target_count = 0;
            led->count = 0;
            write_level(led, led->status == LED_ON);
            continue;
        }
        if (led->target_count != UINT32_MAX) {
            led->count += (uint32_t) completed_periods;
        }

        bool on = led->elapsed_ms < led->on_ms;
        if (led->target_count == UINT32_MAX) {
            on = !on;
        }
        write_level(led, on);
    }
    taskEXIT_CRITICAL(&s_led_lock);
}

LedStatus_t LED_GetStatus(LedId_t id, uint32_t *blink_on_time,
                          uint32_t *blink_off_time, uint32_t *count)
{
    taskENTER_CRITICAL(&s_led_lock);
    led_state_t *led = find_led(id);
    if (led == NULL) {
        taskEXIT_CRITICAL(&s_led_lock);
        return (LedStatus_t) -1;
    }
    const LedStatus_t status = led->status;
    if (blink_on_time != NULL) *blink_on_time = led->on_ms;
    if (blink_off_time != NULL) *blink_off_time = led->off_ms;
    if (count != NULL) *count = led->target_count;
    taskEXIT_CRITICAL(&s_led_lock);
    return status;
}
