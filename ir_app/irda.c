#include "irda.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_ir.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ir_ac.h"
#include "ir_general_entities.h"
#include "ir_proxy.h"
#include "board_kv.h"
#include "board_led.h"
#include "u_ota.h"

static const char *TAG = "ir_trans";
static volatile bool s_learn_started;
static volatile uint32_t s_learn_started_ms;
static char s_learn_name[128];
static portMUX_TYPE s_learned_lock = portMUX_INITIALIZER_UNLOCKED;
static int32_t *s_last_learned_durations;
static size_t s_last_learned_count;
static uint32_t s_last_learned_freq_hz;
static int32_t *s_test_durations;
static volatile size_t s_test_duration_count;
static volatile uint32_t s_test_frequency_hz;
static bool s_initialized;

__attribute__((weak)) void irda_rx_observer(const int32_t *durations, size_t count,
                                           uint32_t frequency_hz)
{
    (void) durations;
    (void) count;
    (void) frequency_hz;
}

static uint32_t irda_fnv1_hash(const char *str)
{
    uint32_t hash = 2166136261UL;
    if (str != NULL) {
        while (*str != '\0') {
            hash *= 16777619UL;
            hash ^= (uint8_t) *str++;
        }
    }
    return hash;
}

static void ir_receive_callback(const int32_t *durations, size_t count,
                                uint32_t frequency_hz, void *context)
{
    (void) context;
    if (durations == NULL || count == 0 || count > BOARD_IR_MAX_DURATIONS) {
        return;
    }
    if (s_test_durations != NULL) {
        memcpy(s_test_durations, durations, count * sizeof(*durations));
        s_test_duration_count = count;
        s_test_frequency_hz = frequency_hz;
        return;
    }

    if (s_learn_started) {
        s_learn_started = false;
        LED_set(LED2_RED, LED_OFF, 0, 0, 0, false);
        const uint32_t frequency = frequency_hz == 0 ? 38000U : frequency_hz;
        taskENTER_CRITICAL(&s_learned_lock);
        if (s_last_learned_durations != NULL) {
            memcpy(s_last_learned_durations, durations, count * sizeof(*durations));
            s_last_learned_count = count;
            s_last_learned_freq_hz = frequency;
        }
        taskEXIT_CRITICAL(&s_learned_lock);
        if (s_learn_name[0] != '\0') {
            ir_raw_esphome_t *raw = heap_caps_calloc(1, sizeof(*raw),
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (raw != NULL) {
                raw->carrier_frequency = frequency;
                raw->length = count > RAW_MAX_LEN ? RAW_MAX_LEN : (uint16_t) count;
                strlcpy(raw->name, s_learn_name, sizeof(raw->name));
                memcpy(raw->raw_timings, durations,
                       raw->length * sizeof(raw->raw_timings[0]));
                char key[16];
                snprintf(key, sizeof(key), "%" PRIu32, irda_fnv1_hash(raw->name));
                (void) board_kv_set(BOARD_KV_IR_RAW_DATA_NAMESPACE, key, raw,
                                    sizeof(*raw));
                printf("save ir raw data: %s(%s), size:%u\n", raw->name, key,
                         (unsigned) raw->length);
                heap_caps_free(raw);
                ir_ac_notify_learned(s_learn_name, frequency, count);
                ir_general_notify_learned(s_learn_name, frequency, count);
            }
        }
    }
    printf("ir rx(%u)(freq:%" PRIu32 "): ", (unsigned) count, frequency_hz);
    for (size_t i = 0; i < count; ++i) {
        printf("%" PRId32 "%s", durations[i], i + 1 == count ? "" : ",");
    }
    printf("\r\n");
    ir_proto_parse((const int *) durations, (int) count);
    ir_proxy_on_receive(durations, count);
    irda_rx_observer(durations, count, frequency_hz == 0 ? 38000U : frequency_hz);
}

static void irda_receive_enable(bool enable)
{
    const esp_err_t err = board_ir_receive_enable(enable);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IR receive %s failed: %s", enable ? "enable" : "disable",
                 esp_err_to_name(err));
    }
}

void irda_learn_name_set(const char *name)
{
    if (!OtaInProgress() && name != NULL) {
        strlcpy(s_learn_name, name, sizeof(s_learn_name));
    }
}

void irda_last_learned_clear(void)
{
    taskENTER_CRITICAL(&s_learned_lock);
    s_last_learned_count = 0;
    s_last_learned_freq_hz = 0;
    taskEXIT_CRITICAL(&s_learned_lock);
}

bool irda_last_learned_get(int32_t *durations, size_t max_durations,
                           size_t *out_count, uint32_t *out_frequency_hz)
{
    if (durations == NULL || max_durations == 0 || out_count == NULL) {
        return false;
    }

    bool ok = false;
    taskENTER_CRITICAL(&s_learned_lock);
    if (s_last_learned_durations != NULL && s_last_learned_count > 0U) {
        const size_t copy_count = s_last_learned_count < max_durations
                                      ? s_last_learned_count
                                      : max_durations;
        memcpy(durations, s_last_learned_durations, copy_count * sizeof(*durations));
        *out_count = copy_count;
        if (out_frequency_hz != NULL) {
            *out_frequency_hz = s_last_learned_freq_hz;
        }
        ok = true;
    }
    taskEXIT_CRITICAL(&s_learned_lock);
    return ok;
}

void irda_learn_set(bool enable)
{
    if (OtaInProgress()) return;
    if (enable) {
        if (s_last_learned_durations == NULL) {
            int32_t *buf = heap_caps_calloc(BOARD_IR_MAX_DURATIONS, sizeof(*buf),
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (buf == NULL) {
                buf = calloc(BOARD_IR_MAX_DURATIONS, sizeof(*buf));
            }
            if (buf != NULL) {
                taskENTER_CRITICAL(&s_learned_lock);
                if (s_last_learned_durations == NULL) {
                    s_last_learned_durations = buf;
                    buf = NULL;
                }
                taskEXIT_CRITICAL(&s_learned_lock);
                if (buf != NULL) {
                    free(buf);
                }
            }
        }
        irda_last_learned_clear();
        s_learn_started_ms = (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS);
        s_learn_started = true;
        LED_set(LED2_RED, LED_ON, 0, 0, 0, false);
    } else {
        s_learn_started = false;
        LED_set(LED2_RED, LED_OFF, 0, 0, 0, false);
    }
    irda_receive_enable(true);
}

void irda_learn_timeout_check(void)
{
    const uint32_t now = (uint32_t) (xTaskGetTickCount() * portTICK_PERIOD_MS);
    if (s_learn_started && now - s_learn_started_ms > 30000U) {
        ESP_LOGW(TAG, "IR learn timeout");
        irda_learn_set(false);
        ir_general_notify_timeout();
        ir_ac_notify_timeout();
    }
}

void irda_init(void)
{
    if (s_initialized) return;
    const esp_err_t err = board_ir_init(ir_receive_callback, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IR component init failed: %s", esp_err_to_name(err));
        return;
    }
    s_initialized = true;
    irda_receive_enable(true);
}

bool irda_product_test(void)
{
    static const int32_t test_durations[] = {9000, 4500, 560, 560, 560, 1690, 560, 560,
        560, 1690, 560, 1690, 560, 560, 560, 1690, 560, 560, 560, 1690, 560, 560,
        560, 560, 560, 1690, 560, 560, 560, 560, 560, 560, 560, 560, 560, 560, 560,
        560, 560, 560, 560, 560, 560, 560, 560, 560, 1690, 560, 560, 560, 560,
        560, 560, 560, 560, 560, 560, 560, 560, 560, 560, 1690, 560, 560, 560,
        1690, 560, 560, 560, 560, 560, 1690, 560, 560, 560, 20000};
    if (s_test_durations == NULL) {
        s_test_durations = heap_caps_calloc(BOARD_IR_MAX_DURATIONS, sizeof(*s_test_durations),
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_test_durations == NULL) return false;
    const size_t test_duration_count = sizeof(test_durations) / sizeof(test_durations[0]);
    for (int attempt = 0; attempt < 5; ++attempt) {
        s_test_duration_count = 0;
        // Product test intentionally exercises the optical loopback path. Keep
        // the receiver enabled while transmitting so the board can capture its
        // own IR burst; normal user sends use irda_send_raw(), which disables RX
        // to avoid feeding transmitted frames back into the protocol parser.
        irda_receive_enable(true);
        const esp_err_t tx_err = board_ir_transmit(test_durations,
                                                   test_duration_count, 38000);
        if (tx_err != ESP_OK) {
            continue;
        }
        const TickType_t started = xTaskGetTickCount();
        while (s_test_duration_count == 0 &&
               xTaskGetTickCount() - started < pdMS_TO_TICKS(5000))
            vTaskDelay(pdMS_TO_TICKS(10));
        if (s_test_duration_count != test_duration_count ||
            s_test_frequency_hz < 30000 || s_test_frequency_hz > 50000) continue;
        bool valid = true;
        // The receiver terminates a frame with BOARD_IR_RX_END_GAP_US after
        // the final falling edge. The final transmitted 20 ms space therefore
        // cannot be measured from an edge and is replaced by the synthetic
        // timeout duration; compare all preceding mark/space pairs.
        for (size_t i = 0; i + 1 < s_test_duration_count; ++i) {
            const int expected = test_durations[i] == 0 ? 1 : test_durations[i];
            if (abs(s_test_durations[i] - test_durations[i]) * 100 / expected > 20) {
                valid = false;
                break;
            }
        }
        if (valid) {
            heap_caps_free(s_test_durations);
            s_test_durations = NULL;
            return true;
        }
    }
    heap_caps_free(s_test_durations);
    s_test_durations = NULL;
    return false;
}
