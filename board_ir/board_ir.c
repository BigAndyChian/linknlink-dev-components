#include "board_ir.h"

#include <string.h>

#include "board_pins.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define BOARD_IR_RX_END_GAP_US       100000
#define BOARD_IR_RX_MIN_CARRIER_GAP  66
#define BOARD_IR_RX_SPACE_MIN_US     200
#define BOARD_IR_TX_DUTY             256

static const char *TAG = "board_ir";

static portMUX_TYPE s_rx_lock = portMUX_INITIALIZER_UNLOCKED;
/* All GPIO ISRs in this project install with non-IRAM flags (LEVEL1/LEVEL3),
 * so ESP-IDF masks them while flash cache is disabled during SPI flash ops. */
static EXT_RAM_BSS_ATTR volatile int32_t s_rx_durations[BOARD_IR_MAX_DURATIONS];
static EXT_RAM_BSS_ATTR int32_t s_callback_durations[BOARD_IR_MAX_DURATIONS];
static volatile size_t s_rx_duration_count;
static volatile int s_carrier_sample_count;
static volatile int64_t s_carrier_tick_acc;
static volatile int64_t s_last_edge_us;
static volatile int64_t s_carrier_period_us;
static volatile uint32_t s_carrier_frequency_hz;

static board_ir_receive_callback_t s_callback;
static void *s_callback_context;
static TaskHandle_t s_rx_task;
static SemaphoreHandle_t s_tx_lock;
static bool s_initialized;
static volatile bool s_receive_enabled;

static void reset_capture_locked(void)
{
    s_rx_duration_count = 0;
    s_carrier_sample_count = 0;
    s_carrier_tick_acc = 0;
    s_last_edge_us = 0;
    s_carrier_period_us = 0;
    s_carrier_frequency_hz = 0;
}

static void reset_capture(void)
{
    taskENTER_CRITICAL(&s_rx_lock);
    reset_capture_locked();
    taskEXIT_CRITICAL(&s_rx_lock);
}

static void IRAM_ATTR ir_gpio_isr(void *context)
{
    (void) context;
    const int64_t now_us = esp_timer_get_time();

    taskENTER_CRITICAL_ISR(&s_rx_lock);
    const int64_t last_edge_us = s_last_edge_us;
    const int64_t difference_us = last_edge_us == 0 ? 0 : now_us - last_edge_us;

    if (last_edge_us != 0 && difference_us < BOARD_IR_RX_MIN_CARRIER_GAP) {
        s_carrier_tick_acc += difference_us;
        ++s_carrier_sample_count;
    }
    s_last_edge_us = now_us;

    if (difference_us > BOARD_IR_RX_SPACE_MIN_US) {
        if (s_carrier_frequency_hz == 0 && s_carrier_tick_acc > 0 &&
            s_carrier_sample_count > 0) {
            s_carrier_frequency_hz =
                (uint32_t) (1000000LL * s_carrier_sample_count / s_carrier_tick_acc);
            s_carrier_period_us = s_carrier_tick_acc / s_carrier_sample_count;
        }
        if (s_rx_duration_count <= BOARD_IR_MAX_DURATIONS - 2U) {
            s_rx_durations[s_rx_duration_count++] =
                (int32_t) (s_carrier_tick_acc + s_carrier_period_us);
            s_rx_durations[s_rx_duration_count++] =
                (int32_t) (difference_us - s_carrier_period_us);
        }
        s_carrier_tick_acc = 0;
        s_carrier_sample_count = 0;
    }
    taskEXIT_CRITICAL_ISR(&s_rx_lock);
}

static void receive_task(void *context)
{
    (void) context;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10));
        if (!s_receive_enabled) {
            continue;
        }

        int64_t last_edge_us;
        taskENTER_CRITICAL(&s_rx_lock);
        last_edge_us = s_last_edge_us;
        taskEXIT_CRITICAL(&s_rx_lock);
        if (last_edge_us == 0 || esp_timer_get_time() - last_edge_us <= BOARD_IR_RX_END_GAP_US) {
            continue;
        }

        gpio_intr_disable(BOARD_PIN_IR_RECEIVE);

        size_t duration_count;
        uint32_t carrier_frequency_hz;
        taskENTER_CRITICAL(&s_rx_lock);
        if (s_rx_duration_count <= BOARD_IR_MAX_DURATIONS - 2U) {
            s_rx_durations[s_rx_duration_count++] =
                (int32_t) (s_carrier_tick_acc + s_carrier_period_us);
            s_rx_durations[s_rx_duration_count++] = BOARD_IR_RX_END_GAP_US;
        }
        duration_count = s_rx_duration_count;
        carrier_frequency_hz = s_carrier_frequency_hz;
        for (size_t i = 0; i < duration_count; ++i) {
            s_callback_durations[i] = s_rx_durations[i];
        }
        reset_capture_locked();
        taskEXIT_CRITICAL(&s_rx_lock);

        if (s_callback != NULL && duration_count > 20 &&
            carrier_frequency_hz > 15000 && carrier_frequency_hz < 66000) {
            s_callback(s_callback_durations, duration_count, carrier_frequency_hz,
                       s_callback_context);
        }
        if (s_receive_enabled) {
            gpio_intr_enable(BOARD_PIN_IR_RECEIVE);
        }
    }
}

esp_err_t board_ir_init(board_ir_receive_callback_t callback, void *context)
{
    if (s_initialized) {
        s_callback = callback;
        s_callback_context = context;
        return ESP_OK;
    }

    s_callback = callback;
    s_callback_context = context;
    s_tx_lock = xSemaphoreCreateMutex();
    if (s_tx_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const gpio_config_t input_config = {
        .pin_bit_mask = 1ULL << BOARD_PIN_IR_RECEIVE,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    esp_err_t err = gpio_config(&input_config);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_tx_lock);
        s_tx_lock = NULL;
        return err;
    }

    err = gpio_isr_handler_add(BOARD_PIN_IR_RECEIVE, ir_gpio_isr, NULL);
    if (err == ESP_ERR_INVALID_STATE) {
        err = gpio_install_isr_service(ESP_INTR_FLAG_LEVEL1);
        if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
            err = gpio_isr_handler_add(BOARD_PIN_IR_RECEIVE, ir_gpio_isr, NULL);
        }
    }
    if (err != ESP_OK) {
        vSemaphoreDelete(s_tx_lock);
        s_tx_lock = NULL;
        return err;
    }

#define BOARD_IR_TASK_STACK_SIZE 4096U
static StackType_t *s_ir_stack = NULL;
static StaticTask_t *s_ir_tcb = NULL;

    gpio_intr_disable(BOARD_PIN_IR_RECEIVE);
    reset_capture();
    /* board_ir_rx task calls receive callbacks that perform NVS Flash writes (such as
     * learning raw IR to KV or saving AC states), so its stack MUST reside in internal RAM
     * to avoid Cache Disabled panics during flash operations. */
    if (!s_ir_stack) {
        s_ir_stack = (StackType_t *) heap_caps_calloc(
            BOARD_IR_TASK_STACK_SIZE, sizeof(StackType_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (!s_ir_tcb) {
        s_ir_tcb = (StaticTask_t *) heap_caps_calloc(
            1, sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (s_ir_stack && s_ir_tcb) {
        s_rx_task = xTaskCreateStatic(receive_task, "board_ir_rx", BOARD_IR_TASK_STACK_SIZE,
                                      NULL, 6, s_ir_stack, s_ir_tcb);
    }
    if (s_rx_task == NULL) {
        if (xTaskCreate(receive_task, "board_ir_rx", 4096, NULL, 6, &s_rx_task) != pdPASS) {
            gpio_isr_handler_remove(BOARD_PIN_IR_RECEIVE);
            vSemaphoreDelete(s_tx_lock);
            s_tx_lock = NULL;
            return ESP_ERR_NO_MEM;
        }
    }

    s_initialized = true;
    ESP_LOGI(TAG, "initialized: TX GPIO%d, RX GPIO%d", BOARD_PIN_IR_SEND,
             BOARD_PIN_IR_RECEIVE);
    return ESP_OK;
}

esp_err_t board_ir_receive_enable(bool enable)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    gpio_intr_disable(BOARD_PIN_IR_RECEIVE);
    reset_capture();
    s_receive_enabled = enable;
    if (enable) {
        return gpio_intr_enable(BOARD_PIN_IR_RECEIVE);
    }
    return ESP_OK;
}

static esp_err_t configure_transmitter(uint32_t carrier_frequency_hz)
{
    const ledc_timer_config_t timer_config = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = carrier_frequency_hz,
        .clk_cfg = LEDC_AUTO_CLK,
        .deconfigure = false,
    };
    esp_err_t err = ledc_timer_config(&timer_config);
    if (err != ESP_OK) {
        return err;
    }

    const ledc_channel_config_t channel_config = {
        .gpio_num = BOARD_PIN_IR_SEND,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
        .sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD,
        .flags = {.output_invert = 0},
    };
    return ledc_channel_config(&channel_config);
}

esp_err_t board_ir_transmit(const int32_t *durations, size_t duration_count,
                            uint32_t carrier_frequency_hz)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (durations == NULL || duration_count == 0 ||
        duration_count > BOARD_IR_MAX_DURATIONS || carrier_frequency_hz == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < duration_count; ++i) {
        if (durations[i] <= 0) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    if (xSemaphoreTake(s_tx_lock, portMAX_DELAY) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = configure_transmitter(carrier_frequency_hz);
    if (err == ESP_OK) {
        vTaskSuspendAll();
        for (size_t i = 0; i < duration_count; ++i) {
            const uint32_t duty = (i & 1U) == 0U ? BOARD_IR_TX_DUTY : 0U;
            esp_err_t duty_err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
            if (duty_err == ESP_OK) {
                duty_err = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
            }
            if (err == ESP_OK && duty_err != ESP_OK) {
                err = duty_err;
            }
            esp_rom_delay_us((uint32_t) durations[i]);
        }
        (void) ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
        (void) ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
        (void) xTaskResumeAll();
    }

    xSemaphoreGive(s_tx_lock);
    return err;
}
