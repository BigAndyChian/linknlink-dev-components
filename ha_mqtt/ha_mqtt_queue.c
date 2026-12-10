#include "ha_mqtt_queue.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "ha_mqtt_queue";

typedef struct {
    uint32_t oid_hash;
    uint32_t tick;   /* full 32-bit tick; a 16-bit field wraps after 65s at 1kHz */
    uint8_t comp;
    uint8_t type;
    uint8_t used : 1;
    uint8_t delay : 1;
} ha_mqtt_node_t;

static EXT_RAM_BSS_ATTR ha_mqtt_node_t s_queue[HA_MQTT_QUEUE_LEN];
static SemaphoreHandle_t s_lock;

static const char *const s_type_str[HA_MQTT_MSG_MAX] = {
    [HA_MQTT_MSG_UNCONFIG] = "unconfig",
    [HA_MQTT_MSG_CONFIG] = "config",
    [HA_MQTT_MSG_AVAILABLE] = "available",
    [HA_MQTT_MSG_STATE] = "state",
};

/* Lower number = higher priority. Discovery and availability must drain
 * before a flood of sensor states can starve them. */
static uint8_t type_priority(uint8_t type)
{
    switch (type) {
    case HA_MQTT_MSG_UNCONFIG:
        return 0U;
    case HA_MQTT_MSG_AVAILABLE:
        return 1U;
    case HA_MQTT_MSG_CONFIG:
        return 2U;
    case HA_MQTT_MSG_STATE:
        return 3U;
    default:
        return 4U;
    }
}

const char *ha_mqtt_msg_type_str(ha_mqtt_msg_type_t type)
{
    if ((unsigned) type >= (unsigned) HA_MQTT_MSG_MAX) {
        return "?";
    }
    return s_type_str[type];
}

bool ha_mqtt_queue_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "failed to create queue mutex");
            return false;
        }
        memset(s_queue, 0, sizeof(s_queue));
    }
    return true;
}

/* Signed difference so the comparison stays correct across tick wrap-around. */
static bool is_due(const ha_mqtt_node_t *node, uint32_t now)
{
    if (!node->delay) {
        return true;
    }
    const int32_t elapsed = (int32_t) (now - node->tick);
    return elapsed >= (int32_t) pdMS_TO_TICKS(HA_MQTT_STATE_DELAY_MS);
}

bool ha_mqtt_queue_in(ha_mqtt_comp_t comp, uint32_t oid_hash,
                      ha_mqtt_msg_type_t type, bool delay)
{
    if ((unsigned) type >= (unsigned) HA_MQTT_MSG_MAX) {
        return false;
    }
    if (type != HA_MQTT_MSG_AVAILABLE &&
        (unsigned) comp >= (unsigned) HA_MQTT_COMP_MAX) {
        return false;
    }
    if (s_lock == NULL) {
        return false;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGW(TAG, "enqueue timeout (%s)", ha_mqtt_msg_type_str(type));
        return false;
    }

    const uint32_t now = (uint32_t) xTaskGetTickCount();
    int free_slot = -1;
    bool queued = false;

    for (size_t i = 0U; i < HA_MQTT_QUEUE_LEN; i++) {
        ha_mqtt_node_t *node = &s_queue[i];
        if (!node->used) {
            if (free_slot < 0) {
                free_slot = (int) i;
            }
            continue;
        }
        if (node->comp != (uint8_t) comp || node->oid_hash != oid_hash) {
            continue;
        }
        /* A delete that races with a just-queued discovery must win: drop the
         * CONFIG/STATE so a dead entity is not rediscovered. */
        if (type == HA_MQTT_MSG_UNCONFIG &&
            (node->type == (uint8_t) HA_MQTT_MSG_CONFIG ||
             node->type == (uint8_t) HA_MQTT_MSG_STATE)) {
            node->used = 0U;
            continue;
        }
        /* Coalesce: an identical message is already pending. A sensor updating
         * faster than the queue drains must not crowd out other entities. */
        if (node->type == (uint8_t) type) {
            if (node->delay && !delay) {
                node->delay = 0U;
                node->tick = now;
            }
            queued = true;
            break;
        }
    }

    if (!queued) {
        if (free_slot < 0) {
            xSemaphoreGive(s_lock);
            ESP_LOGW(TAG, "queue full, dropping %s", ha_mqtt_msg_type_str(type));
            return false;
        }
        ha_mqtt_node_t *node = &s_queue[free_slot];
        node->comp = (uint8_t) comp;
        node->type = (uint8_t) type;
        node->oid_hash = oid_hash;
        node->tick = now;
        node->delay = delay ? 1U : 0U;
        node->used = 1U;
    }

    xSemaphoreGive(s_lock);
    return true;
}

void ha_mqtt_queue_process(void)
{
    if (s_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return;
    }

    const uint32_t now = (uint32_t) xTaskGetTickCount();
    ha_mqtt_node_t job = {0};
    int best = -1;
    uint8_t best_prio = 0xFFU;

    for (size_t i = 0U; i < HA_MQTT_QUEUE_LEN; i++) {
        ha_mqtt_node_t *node = &s_queue[i];
        if (!node->used || !is_due(node, now)) {
            continue;
        }
        const uint8_t prio = type_priority(node->type);
        if (best < 0 || prio < best_prio) {
            best = (int) i;
            best_prio = prio;
        }
    }
    if (best >= 0) {
        job = s_queue[best];
        s_queue[best].used = 0U;
    }
    xSemaphoreGive(s_lock);

    if (best < 0) {
        return;
    }

    /* Dispatch outside the lock: it builds JSON, publishes over the network and
     * re-enters ha_mqtt_queue_in() to schedule the follow-up state. */
    const ha_mqtt_comp_t comp = (ha_mqtt_comp_t) job.comp;
    const ha_mqtt_msg_type_t type = (ha_mqtt_msg_type_t) job.type;

    if (!ha_mqtt_dispatch(comp, job.oid_hash, type)) {
        /* Entity disappeared between enqueue and dispatch. Expected during BLE
         * HID unpairing or A/C code deletion; nothing to recover. UNCONFIG
         * does not need a live entity and must never take this path. */
        ESP_LOGD(TAG, "dropped %s for stale entity %08lx",
                 ha_mqtt_msg_type_str(type), (unsigned long) job.oid_hash);
        return;
    }

    /* Home Assistant needs a moment to materialise the entity before it can
     * accept a state for it, so pair every discovery with a delayed state. */
    if (type == HA_MQTT_MSG_CONFIG) {
        (void) ha_mqtt_queue_in(comp, job.oid_hash, HA_MQTT_MSG_STATE, true);
    }
}

void ha_mqtt_queue_clear(void)
{
    if (s_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return;
    }
    /* Keep UNCONFIG nodes. A BLE remote or A/C may be deleted while the
     * broker is down; the retained discovery document must still be
     * retracted on the next connect. */
    for (size_t i = 0U; i < HA_MQTT_QUEUE_LEN; i++) {
        ha_mqtt_node_t *node = &s_queue[i];
        if (node->used && node->type != (uint8_t) HA_MQTT_MSG_UNCONFIG) {
            node->used = 0U;
        }
    }
    xSemaphoreGive(s_lock);
}

size_t ha_mqtt_queue_pending(void)
{
    if (s_lock == NULL) {
        return 0U;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) != pdTRUE) {
        return 0U;
    }
    size_t count = 0U;
    for (size_t i = 0U; i < HA_MQTT_QUEUE_LEN; i++) {
        if (s_queue[i].used) {
            count++;
        }
    }
    xSemaphoreGive(s_lock);
    return count;
}
