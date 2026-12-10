#include "system_diagnostics.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "board_kv.h"
#include "board_network.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "system_diag";

#define SYSTEM_DIAGNOSTICS_TASK_STACK_SIZE 4096U
#define SYSTEM_DIAGNOSTICS_TASK_PRIORITY   1U
#define SYSTEM_DIAGNOSTICS_INITIAL_DELAY_MS 100U
#define SYSTEM_DIAGNOSTICS_TASK_HEADROOM   4U

#define TASK_HEADER_FORMAT "%-16s %-10s %-10s %-8s\n"
#define TASK_ROW_FORMAT    "%-16s %-10u %-10u %-8u\n"
#define SUMMARY_FORMAT                                                        \
    "free heap: %u (inner: %u, psram: %u), wifi addr: %s, rssi: %d, "      \
    "run: %u m, reboot: %d."

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_task;
static StaticTask_t *s_task_tcb;
static StackType_t *s_task_stack;
static bool s_starting;
static TickType_t s_interval_ticks =
    pdMS_TO_TICKS(SYSTEM_DIAGNOSTICS_DEFAULT_INTERVAL_MS);
static system_diagnostics_dump_callback_t s_callback;
static void *s_callback_context;
static unsigned int s_dump_count;

static void *diagnostics_calloc(size_t count, size_t size)
{
    void *memory = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM);
    if (memory == NULL) {
        memory = heap_caps_calloc(count, size,
                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return memory;
}

static bool add_formatted_length(size_t *total, const char *format, ...)
{
    if (total == NULL || format == NULL) {
        return false;
    }
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(NULL, 0, format, arguments);
    va_end(arguments);
    if (length < 0 || *total > SIZE_MAX - (size_t) length) {
        return false;
    }
    *total += (size_t) length;
    return true;
}

static bool append_formatted(char *buffer, size_t capacity, size_t *used,
                             const char *format, ...)
{
    if (buffer == NULL || used == NULL || format == NULL || *used >= capacity) {
        return false;
    }
    va_list arguments;
    va_start(arguments, format);
    const int written = vsnprintf(buffer + *used, capacity - *used,
                                  format, arguments);
    va_end(arguments);
    if (written < 0 || (size_t) written >= capacity - *used) {
        return false;
    }
    *used += (size_t) written;
    return true;
}

static void notify_dump_complete(void)
{
    system_diagnostics_dump_callback_t callback;
    void *context;
    taskENTER_CRITICAL(&s_lock);
    callback = s_callback;
    context = s_callback_context;
    taskEXIT_CRITICAL(&s_lock);
    if (callback != NULL) {
        callback(context);
    }
}

/* Write the complete pre-formatted report directly to stdout in one contiguous
 * block so ESPHome's per-line task log ring buffer neither prefixes every row
 * nor truncates trailing lines when 30+ task rows are emitted at once. */
static void log_complete_text(const char *text)
{
    if (text == NULL || esp_log_level_get(TAG) < ESP_LOG_INFO) {
        return;
    }
    ESP_LOGI(TAG, "%s", text);
}

static void dump_diagnostics(void)
{
    const size_t heap_size_internal =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t heap_size_psram =
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t heap_size_total = heap_size_internal + heap_size_psram;

    const UBaseType_t task_capacity =
        uxTaskGetNumberOfTasks() + SYSTEM_DIAGNOSTICS_TASK_HEADROOM;
    TaskStatus_t *task_status = diagnostics_calloc(task_capacity,
                                                   sizeof(*task_status));
    if (task_status == NULL) {
        ESP_LOGE(TAG, "failed to allocate task status snapshot");
        return;
    }
    const UBaseType_t task_count =
        uxTaskGetSystemState(task_status, task_capacity, NULL);
    if (task_count == 0U) {
        ESP_LOGW(TAG, "task status snapshot is empty");
    }

    char ip_address[20] = {0};
    int rssi = 0;
    if (board_network_get_ipv4_string(ip_address, sizeof(ip_address))) {
        (void) esp_wifi_sta_get_rssi(&rssi);
    }
    const unsigned int run_count = s_dump_count;
    const int reset_reason = (int) esp_reset_reason();

    size_t required_size = 1U; /* Null terminator. */
    bool complete = add_formatted_length(&required_size,
                                         "task_total_num:%u.\n",
                                         (unsigned int) task_count) &&
                    add_formatted_length(&required_size, TASK_HEADER_FORMAT,
                                         "taskName", "priority", "taskNum", "MinStk");
    for (UBaseType_t i = 0; complete && i < task_count; ++i) {
        complete = add_formatted_length(
            &required_size, TASK_ROW_FORMAT, task_status[i].pcTaskName,
            (unsigned int) task_status[i].uxCurrentPriority,
            (unsigned int) task_status[i].xTaskNumber,
            (unsigned int) task_status[i].usStackHighWaterMark);
    }
    if (complete) {
        complete = add_formatted_length(
            &required_size, SUMMARY_FORMAT, (unsigned int) heap_size_total,
            (unsigned int) heap_size_internal,
            (unsigned int) heap_size_psram, ip_address, rssi,
            run_count, reset_reason);
    }
    if (!complete) {
        ESP_LOGE(TAG, "failed to calculate complete diagnostics length");
        heap_caps_free(task_status);
        return;
    }

    char *debug_buffer = diagnostics_calloc(required_size, sizeof(char));
    if (debug_buffer == NULL) {
        ESP_LOGE(TAG, "failed to allocate %u-byte diagnostics buffer",
                 (unsigned int) required_size);
        heap_caps_free(task_status);
        return;
    }

    size_t used = 0U;
    complete = append_formatted(debug_buffer, required_size, &used,
                                "task_total_num:%u.\n",
                                (unsigned int) task_count) &&
               append_formatted(debug_buffer, required_size, &used,
                                TASK_HEADER_FORMAT,
                                "taskName", "priority", "taskNum", "MinStk");
    for (UBaseType_t i = 0; complete && i < task_count; ++i) {
        complete = append_formatted(
            debug_buffer, required_size, &used, TASK_ROW_FORMAT,
            task_status[i].pcTaskName,
            (unsigned int) task_status[i].uxCurrentPriority,
            (unsigned int) task_status[i].xTaskNumber,
            (unsigned int) task_status[i].usStackHighWaterMark);
    }
    if (complete) {
        complete = append_formatted(
            debug_buffer, required_size, &used, SUMMARY_FORMAT,
            (unsigned int) heap_size_total,
            (unsigned int) heap_size_internal,
            (unsigned int) heap_size_psram, ip_address, rssi,
            run_count, reset_reason);
    }

    const bool dump_complete = complete && used + 1U == required_size;
    if (dump_complete) {
        log_complete_text(debug_buffer);
        board_kv_dump_stats();
        ++s_dump_count;
    } else {
        ESP_LOGE(TAG, "diagnostics formatting was incomplete (%u/%u bytes)",
                 (unsigned int) used, (unsigned int) (required_size - 1U));
    }
    heap_caps_free(debug_buffer);
    heap_caps_free(task_status);
    if (dump_complete) {
        notify_dump_complete();
    }
}

static void diagnostics_task(void *context)
{
    (void) context;
    vTaskDelay(pdMS_TO_TICKS(SYSTEM_DIAGNOSTICS_INITIAL_DELAY_MS));
    while (true) {
        dump_diagnostics();
        taskENTER_CRITICAL(&s_lock);
        const TickType_t interval_ticks = s_interval_ticks;
        taskEXIT_CRITICAL(&s_lock);
        (void) ulTaskNotifyTake(pdTRUE, interval_ticks);
    }
}

esp_err_t system_diagnostics_start(const system_diagnostics_config_t *config)
{
    if (config == NULL || config->interval_ms == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    const TickType_t interval_ticks = pdMS_TO_TICKS(config->interval_ms);
    if (interval_ticks == 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_lock);
    s_interval_ticks = interval_ticks;
    s_callback = config->dump_complete_callback;
    s_callback_context = config->callback_context;
    if (s_task != NULL || s_starting) {
        taskEXIT_CRITICAL(&s_lock);
        return ESP_OK;
    }
    s_starting = true;
    taskEXIT_CRITICAL(&s_lock);

    if (s_task_stack == NULL) {
        s_task_stack = (StackType_t *) heap_caps_calloc(
            SYSTEM_DIAGNOSTICS_TASK_STACK_SIZE, sizeof(StackType_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_task_stack == NULL) {
            ESP_LOGW(TAG, "failed to allocate task stack in PSRAM, falling back to internal RAM");
            s_task_stack = (StackType_t *) heap_caps_calloc(
                SYSTEM_DIAGNOSTICS_TASK_STACK_SIZE, sizeof(StackType_t),
                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
    }
    if (s_task_tcb == NULL) {
        s_task_tcb = (StaticTask_t *) heap_caps_calloc(
            1, sizeof(StaticTask_t),
            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }

    if (s_task_stack == NULL || s_task_tcb == NULL) {
        if (s_task_stack != NULL) {
            heap_caps_free(s_task_stack);
            s_task_stack = NULL;
        }
        if (s_task_tcb != NULL) {
            heap_caps_free(s_task_tcb);
            s_task_tcb = NULL;
        }
        taskENTER_CRITICAL(&s_lock);
        s_starting = false;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGE(TAG, "failed to allocate task memory");
        return ESP_ERR_NO_MEM;
    }

    TaskHandle_t task = xTaskCreateStatic(
        diagnostics_task, "system_diag", SYSTEM_DIAGNOSTICS_TASK_STACK_SIZE,
        NULL, SYSTEM_DIAGNOSTICS_TASK_PRIORITY, s_task_stack, s_task_tcb);

    taskENTER_CRITICAL(&s_lock);
    s_starting = false;
    if (task != NULL) {
        s_task = task;
    }
    taskEXIT_CRITICAL(&s_lock);

    if (task == NULL) {
        ESP_LOGE(TAG, "xTaskCreateStatic failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "system_diag task created with stack in %s",
             esp_ptr_external_ram(s_task_stack) ? "PSRAM" : "internal RAM");
    return ESP_OK;
}

esp_err_t system_diagnostics_dump_now(void)
{
    taskENTER_CRITICAL(&s_lock);
    const TaskHandle_t task = s_task;
    taskEXIT_CRITICAL(&s_lock);
    if (task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xTaskNotifyGive(task);
    return ESP_OK;
}
