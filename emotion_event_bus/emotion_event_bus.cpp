#include "emotion_event_bus.h"

#include <algorithm>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <sdkconfig.h>

struct emotion_event_listener {
    QueueHandle_t queue;
    uint8_t *queue_storage;
    StaticQueue_t queue_control;
    bool used;
    TaskHandle_t task;
    uint32_t pending_state;
    uint8_t next_state;
};

namespace {
constexpr char kTag[] = "emotion_events";
constexpr size_t kOrderedQueueLength = 16;
/* Matter is the primary consumer. Cloud/HA uses one listener; the
 * provisioning-mode triple-click task uses a second. */
constexpr size_t kMaxListeners = 2;
constexpr UBaseType_t kNotificationIndex = 1;
constexpr uint32_t kNotifyOrdered = 1U << 0;
constexpr uint32_t kNotifyState = 1U << 1;
constexpr uint32_t kNotifyMask = kNotifyOrdered | kNotifyState;
static_assert(CONFIG_FREERTOS_TASK_NOTIFICATION_ARRAY_ENTRIES > kNotificationIndex,
              "emotion_event_bus requires FreeRTOS task notification index 1");

struct ordered_button_event_t {
    int64_t timestamp_us;
    uint8_t id;
    emotion_button_action_t action;
};

struct latest_state_t {
    emotion_event_type_t type;
    bool valid;
    emotion_product_event_t event;
};

StaticQueue_t s_queue_control = {};
QueueHandle_t s_queue = nullptr;
uint8_t *s_queue_storage = nullptr;
size_t s_queue_storage_bytes = 0;
SemaphoreHandle_t s_listener_lock = nullptr;
emotion_event_listener s_listeners[kMaxListeners] = {};
constexpr emotion_event_type_t kLatestTypes[] = {
    EMOTION_EVENT_SHTXX_READING,
    EMOTION_EVENT_RADAR_STATE,
    EMOTION_EVENT_IR_TX,
    EMOTION_EVENT_LED,
    EMOTION_EVENT_HVAC_STATE,
    EMOTION_EVENT_IR_LEARNING,
    EMOTION_EVENT_OPT3004_READING,
    EMOTION_EVENT_HVAC_SUBDEVICE_STATE,
};
constexpr size_t kLatestStateCount = sizeof(kLatestTypes) / sizeof(kLatestTypes[0]);
latest_state_t *s_latest = nullptr;
bool s_latest_in_psram = false;
portMUX_TYPE s_state_lock = portMUX_INITIALIZER_UNLOCKED;
uint32_t s_pending_state = 0;
uint8_t s_next_state = 0;
TaskHandle_t s_consumer_task = nullptr;

uint8_t *allocate_queue_storage(size_t bytes, bool *from_psram)
{
    if (from_psram != nullptr) {
        *from_psram = false;
    }
    uint8_t *storage = static_cast<uint8_t *>(heap_caps_malloc(
        bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (storage != nullptr) {
        if (from_psram != nullptr) {
            *from_psram = true;
        }
        return storage;
    }
    return static_cast<uint8_t *>(heap_caps_malloc(
        bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

bool latest_slot(emotion_event_type_t type, size_t *index)
{
    for (size_t i = 0; i < kLatestStateCount; ++i) {
        if (kLatestTypes[i] == type) {
            if (index != nullptr) {
                *index = i;
            }
            return true;
        }
    }
    return false;
}

uint32_t state_bit(size_t index)
{
    return 1U << index;
}

bool take_latest(uint32_t *pending, uint8_t *next_state,
                 emotion_product_event_t *event)
{
    if (pending == nullptr || next_state == nullptr || event == nullptr) {
        return false;
    }

    bool found = false;
    portENTER_CRITICAL(&s_state_lock);
    for (size_t offset = 0; offset < kLatestStateCount; ++offset) {
        const size_t i = (*next_state + offset) % kLatestStateCount;
        const uint32_t bit = state_bit(i);
        if ((*pending & bit) != 0 && s_latest[i].valid) {
            *pending &= ~bit;
            *next_state = static_cast<uint8_t>((i + 1U) % kLatestStateCount);
            *event = s_latest[i].event;
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&s_state_lock);
    return found;
}

bool receive_button(QueueHandle_t queue, emotion_product_event_t *event)
{
    ordered_button_event_t button = {};
    if (xQueueReceive(queue, &button, 0) != pdTRUE) {
        return false;
    }
    *event = {};
    event->type = EMOTION_EVENT_BUTTON;
    event->timestamp_us = button.timestamp_us;
    event->data.button.id = button.id;
    event->data.button.action = button.action;
    return true;
}

uint32_t valid_latest_mask()
{
    uint32_t mask = 0;
    portENTER_CRITICAL(&s_state_lock);
    for (size_t i = 0; i < kLatestStateCount; ++i) {
        if (s_latest[i].valid) {
            mask |= state_bit(i);
        }
    }
    portEXIT_CRITICAL(&s_state_lock);
    return mask;
}

TaskHandle_t consumer_task_snapshot()
{
    TaskHandle_t task = nullptr;
    portENTER_CRITICAL(&s_state_lock);
    task = s_consumer_task;
    portEXIT_CRITICAL(&s_state_lock);
    return task;
}

TickType_t remaining_ticks(TickType_t started, TickType_t timeout)
{
    if (timeout == portMAX_DELAY) {
        return portMAX_DELAY;
    }
    const TickType_t elapsed = xTaskGetTickCount() - started;
    return elapsed >= timeout ? 0 : timeout - elapsed;
}

} // namespace

extern "C" esp_err_t emotion_event_bus_init(void)
{
    if (s_queue != nullptr) {
        return ESP_OK;
    }

    s_latest = static_cast<latest_state_t *>(heap_caps_calloc(
        kLatestStateCount, sizeof(latest_state_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_latest != nullptr) {
        s_latest_in_psram = true;
    } else {
        s_latest = static_cast<latest_state_t *>(heap_caps_calloc(
            kLatestStateCount, sizeof(latest_state_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    if (s_latest == nullptr) {
        ESP_LOGE(kTag, "failed to allocate latest-state slots");
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < kLatestStateCount; ++i) {
        s_latest[i].type = kLatestTypes[i];
    }

    bool queue_in_psram = false;
    s_queue_storage_bytes = kOrderedQueueLength * sizeof(ordered_button_event_t);
    s_queue_storage = allocate_queue_storage(s_queue_storage_bytes, &queue_in_psram);
    if (s_queue_storage == nullptr) {
        ESP_LOGE(kTag, "failed to allocate ordered event queue storage (%u bytes)",
                 static_cast<unsigned>(s_queue_storage_bytes));
        heap_caps_free(s_latest);
        s_latest = nullptr;
        s_latest_in_psram = false;
        s_queue_storage_bytes = 0;
        return ESP_ERR_NO_MEM;
    }
    s_queue = xQueueCreateStatic(kOrderedQueueLength, sizeof(ordered_button_event_t),
                                 s_queue_storage, &s_queue_control);
    if (s_queue == nullptr) {
        heap_caps_free(s_queue_storage);
        heap_caps_free(s_latest);
        s_queue_storage = nullptr;
        s_latest = nullptr;
        s_latest_in_psram = false;
        s_queue_storage_bytes = 0;
        ESP_LOGE(kTag, "failed to create ordered product event queue");
        return ESP_ERR_NO_MEM;
    }

    s_listener_lock = xSemaphoreCreateMutex();
    if (s_listener_lock == nullptr) {
        vQueueDelete(s_queue);
        heap_caps_free(s_queue_storage);
        heap_caps_free(s_latest);
        s_queue = nullptr;
        s_queue_storage = nullptr;
        s_latest = nullptr;
        s_latest_in_psram = false;
        s_queue_storage_bytes = 0;
        ESP_LOGE(kTag, "failed to create listener lock");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(kTag,
             "event bus ready: button queue depth=%u item=%u storage=%s (%u bytes); "
             "latest states=%u storage=%s (%u bytes)",
             static_cast<unsigned>(kOrderedQueueLength),
             static_cast<unsigned>(sizeof(ordered_button_event_t)),
             queue_in_psram ? "PSRAM" : "internal SRAM",
             static_cast<unsigned>(s_queue_storage_bytes),
             static_cast<unsigned>(kLatestStateCount),
             s_latest_in_psram ? "PSRAM" : "internal SRAM",
             static_cast<unsigned>(kLatestStateCount * sizeof(latest_state_t)));
    if (!queue_in_psram || !s_latest_in_psram) {
        ESP_LOGW(kTag, "PSRAM event storage unavailable; internal-SRAM fallback is active");
    }
    return ESP_OK;
}

extern "C" esp_err_t emotion_event_publish(const emotion_product_event_t *event)
{
    if (event == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_queue == nullptr) {
        const esp_err_t init_err = emotion_event_bus_init();
        if (init_err != ESP_OK) {
            return init_err;
        }
    }

    emotion_product_event_t copy = *event;
    if (copy.timestamp_us == 0) {
        copy.timestamp_us = esp_timer_get_time();
    }

    size_t state_index = 0;
    if (latest_slot(copy.type, &state_index)) {
        TaskHandle_t listener_tasks[kMaxListeners] = {};
        size_t listener_task_count = 0;
        TaskHandle_t consumer = nullptr;

        portENTER_CRITICAL(&s_state_lock);
        s_latest[state_index].event = copy;
        s_latest[state_index].valid = true;
        s_pending_state |= state_bit(state_index);
        consumer = s_consumer_task;
        portEXIT_CRITICAL(&s_state_lock);

        xSemaphoreTake(s_listener_lock, portMAX_DELAY);
        portENTER_CRITICAL(&s_state_lock);
        for (auto &listener : s_listeners) {
            if (listener.used) {
                listener.pending_state |= state_bit(state_index);
                if (listener.task != nullptr && listener_task_count < kMaxListeners) {
                    listener_tasks[listener_task_count++] = listener.task;
                }
            }
        }
        portEXIT_CRITICAL(&s_state_lock);
        xSemaphoreGive(s_listener_lock);

        if (consumer != nullptr) {
            (void)xTaskNotifyIndexed(consumer, kNotificationIndex, kNotifyState, eSetBits);
        }
        for (size_t i = 0; i < listener_task_count; ++i) {
            (void)xTaskNotifyIndexed(listener_tasks[i], kNotificationIndex, kNotifyState, eSetBits);
        }
        return ESP_OK;
    }

    if (copy.type != EMOTION_EVENT_BUTTON) {
        ESP_LOGE(kTag, "event type=%d has no latest-state slot", static_cast<int>(copy.type));
        return ESP_ERR_NOT_SUPPORTED;
    }

    const ordered_button_event_t button = {
        .timestamp_us = copy.timestamp_us,
        .id = copy.data.button.id,
        .action = copy.data.button.action,
    };

    esp_err_t result = ESP_OK;
    const BaseType_t queued = xQueueSend(s_queue, &button, 0);
    if (queued != pdTRUE) {
        ESP_LOGW(kTag, "ordered event queue full, dropping event type=%d", static_cast<int>(copy.type));
        result = ESP_ERR_TIMEOUT;
    }
    const TaskHandle_t consumer = consumer_task_snapshot();
    if (queued == pdTRUE && consumer != nullptr) {
        (void)xTaskNotifyIndexed(consumer, kNotificationIndex, kNotifyOrdered, eSetBits);
    }

    xSemaphoreTake(s_listener_lock, portMAX_DELAY);
    for (auto &listener : s_listeners) {
        if (!listener.used || listener.queue == nullptr) {
            continue;
        }
        if (xQueueSend(listener.queue, &button, 0) != pdTRUE) {
            ESP_LOGW(kTag, "ordered listener queue full, dropping event type=%d", static_cast<int>(copy.type));
            result = ESP_ERR_TIMEOUT;
        } else if (listener.task != nullptr) {
            (void)xTaskNotifyIndexed(listener.task, kNotificationIndex, kNotifyOrdered, eSetBits);
        }
    }
    xSemaphoreGive(s_listener_lock);
    return result;
}

extern "C" esp_err_t emotion_event_consumer_attach_task(TaskHandle_t task)
{
    if (task == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_queue == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    portENTER_CRITICAL(&s_state_lock);
    s_consumer_task = task;
    portEXIT_CRITICAL(&s_state_lock);
    /* Wake once to drain anything published before the task was attached. */
    (void)xTaskNotifyIndexed(task, kNotificationIndex, kNotifyMask, eSetBits);
    return ESP_OK;
}

extern "C" esp_err_t emotion_event_receive(emotion_product_event_t *event,
                                             uint32_t timeout_ms)
{
    if (event == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_queue == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    const TickType_t timeout = timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    const TickType_t started = xTaskGetTickCount();
    while (true) {
        if (receive_button(s_queue, event)) {
            return ESP_OK;
        }
        if (take_latest(&s_pending_state, &s_next_state, event)) {
            return ESP_OK;
        }

        const TickType_t wait = remaining_ticks(started, timeout);
        if (wait == 0) {
            return ESP_ERR_TIMEOUT;
        }
        const TaskHandle_t task = consumer_task_snapshot();
        if (task == nullptr) {
            const TickType_t poll = std::min(wait, pdMS_TO_TICKS(50));
            ordered_button_event_t ignored = {};
            if (xQueueReceive(s_queue, &ignored, poll) == pdTRUE) {
                *event = {};
                event->type = EMOTION_EVENT_BUTTON;
                event->timestamp_us = ignored.timestamp_us;
                event->data.button.id = ignored.id;
                event->data.button.action = ignored.action;
                return ESP_OK;
            }
            continue;
        }
        uint32_t notification = 0;
        (void)xTaskNotifyWaitIndexed(kNotificationIndex, 0, kNotifyMask, &notification, wait);
    }
}

extern "C" esp_err_t emotion_event_listener_register(size_t queue_length,
                                                       emotion_event_listener_handle_t *listener)
{
    if (queue_length == 0 || listener == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    *listener = nullptr;
    const esp_err_t init_err = emotion_event_bus_init();
    if (init_err != ESP_OK) {
        return init_err;
    }

    queue_length = std::min(queue_length, kOrderedQueueLength);
    const size_t storage_bytes = queue_length * sizeof(ordered_button_event_t);
    bool queue_in_psram = false;
    uint8_t *storage = allocate_queue_storage(storage_bytes, &queue_in_psram);
    if (storage == nullptr) {
        ESP_LOGE(kTag, "failed to allocate listener queue storage (%u bytes)",
                 static_cast<unsigned>(storage_bytes));
        return ESP_ERR_NO_MEM;
    }
    QueueHandle_t queue = nullptr;
    xSemaphoreTake(s_listener_lock, portMAX_DELAY);
    for (auto &slot : s_listeners) {
        if (!slot.used) {
            queue = xQueueCreateStatic(queue_length, sizeof(ordered_button_event_t),
                                       storage, &slot.queue_control);
            if (queue != nullptr) {
                slot.queue = queue;
                slot.queue_storage = storage;
                slot.used = true;
                slot.task = nullptr;
                slot.pending_state = valid_latest_mask();
                slot.next_state = 0;
                *listener = &slot;
            }
            break;
        }
    }
    xSemaphoreGive(s_listener_lock);
    if (queue == nullptr) {
        heap_caps_free(storage);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGD(kTag, "listener queue registered depth=%u storage=%s",
             static_cast<unsigned>(queue_length), queue_in_psram ? "PSRAM" : "internal SRAM");
    return ESP_OK;
}

extern "C" esp_err_t emotion_event_listener_set_task(emotion_event_listener_handle_t listener,
                                                       TaskHandle_t task)
{
    if (listener == nullptr || task == nullptr || s_listener_lock == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_listener_lock, portMAX_DELAY);
    if (!listener->used || listener->queue == nullptr) {
        xSemaphoreGive(s_listener_lock);
        return ESP_ERR_INVALID_STATE;
    }
    portENTER_CRITICAL(&s_state_lock);
    listener->task = task;
    portEXIT_CRITICAL(&s_state_lock);
    (void)xTaskNotifyIndexed(task, kNotificationIndex, kNotifyMask, eSetBits);
    xSemaphoreGive(s_listener_lock);
    return ESP_OK;
}

extern "C" esp_err_t emotion_event_listener_receive(emotion_event_listener_handle_t listener,
                                                      emotion_product_event_t *event,
                                                      uint32_t timeout_ms)
{
    if (listener == nullptr || event == nullptr || !listener->used || listener->queue == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    const TickType_t timeout = timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    const TickType_t started = xTaskGetTickCount();
    while (true) {
        if (receive_button(listener->queue, event)) {
            return ESP_OK;
        }
        if (take_latest(&listener->pending_state, &listener->next_state, event)) {
            return ESP_OK;
        }

        const TickType_t wait = remaining_ticks(started, timeout);
        if (wait == 0) {
            return ESP_ERR_TIMEOUT;
        }
        const TaskHandle_t task = listener->task;
        if (task == nullptr) {
            const TickType_t poll = std::min(wait, pdMS_TO_TICKS(50));
            ordered_button_event_t ignored = {};
            if (xQueueReceive(listener->queue, &ignored, poll) == pdTRUE) {
                *event = {};
                event->type = EMOTION_EVENT_BUTTON;
                event->timestamp_us = ignored.timestamp_us;
                event->data.button.id = ignored.id;
                event->data.button.action = ignored.action;
                return ESP_OK;
            }
            continue;
        }
        uint32_t notification = 0;
        (void)xTaskNotifyWaitIndexed(kNotificationIndex, 0, kNotifyMask, &notification, wait);
    }
}

extern "C" esp_err_t emotion_event_listener_unregister(emotion_event_listener_handle_t listener)
{
    if (listener == nullptr || s_listener_lock == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_listener_lock, portMAX_DELAY);
    if (!listener->used || listener->queue == nullptr) {
        xSemaphoreGive(s_listener_lock);
        return ESP_ERR_INVALID_STATE;
    }
    QueueHandle_t queue = listener->queue;
    uint8_t *storage = listener->queue_storage;
    portENTER_CRITICAL(&s_state_lock);
    listener->queue = nullptr;
    listener->queue_storage = nullptr;
    listener->used = false;
    listener->task = nullptr;
    listener->pending_state = 0;
    listener->next_state = 0;
    portEXIT_CRITICAL(&s_state_lock);
    xSemaphoreGive(s_listener_lock);
    vQueueDelete(queue);
    heap_caps_free(storage);
    return ESP_OK;
}
