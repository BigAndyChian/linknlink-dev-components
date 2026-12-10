#pragma once

/*
 * L2 - Outbound message scheduling.
 *
 * Every MQTT side effect goes through this queue so that:
 *   - the MQTT event task never builds JSON or publishes (it only enqueues);
 *   - discovery bursts are rate limited to one message per tick;
 *   - a state update is automatically re-scheduled 4s after its discovery,
 *     giving Home Assistant time to materialise the entity first.
 *
 * Nodes store values (component type + object_id hash), never pointers.
 * Entities are created and destroyed at runtime (BLE HID pairing, learned A/C
 * codes), so a queued pointer could dangle. The consumer resolves the hash back
 * to a live entity and silently drops the message when it no longer exists.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ha_mqtt_topic.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    HA_MQTT_MSG_UNCONFIG = 0, /* empty retained payload, removes the entity */
    HA_MQTT_MSG_CONFIG,       /* discovery payload */
    HA_MQTT_MSG_AVAILABLE,    /* device-wide online marker */
    HA_MQTT_MSG_STATE,        /* entity state */
    HA_MQTT_MSG_MAX
} ha_mqtt_msg_type_t;

/* Delay inserted between a discovery message and its follow-up state. */
#define HA_MQTT_STATE_DELAY_MS 4000U

/* Queue depth. Each slot is 12 bytes, so the whole queue fits in internal RAM
 * and does not need PSRAM. */
#define HA_MQTT_QUEUE_LEN 256U

const char *ha_mqtt_msg_type_str(ha_mqtt_msg_type_t type);

/* Must be called once before any other queue function. Idempotent. */
bool ha_mqtt_queue_init(void);

/* Enqueue one message. Safe to call from the MQTT event task, from ESPHome's
 * loop and from application tasks.
 *
 * `oid_hash` is EntityBase::get_object_id_hash(); it is ignored for
 * HA_MQTT_MSG_AVAILABLE, which is device-wide.
 *
 * When `delay` is true the message is held back by HA_MQTT_STATE_DELAY_MS.
 *
 * Re-queuing an identical pending message is coalesced instead of consuming a
 * second slot: a sensor updating faster than the queue drains must not be able
 * to starve discovery messages.
 *
 * Returns false when the queue is full. */
bool ha_mqtt_queue_in(ha_mqtt_comp_t comp, uint32_t oid_hash,
                      ha_mqtt_msg_type_t type, bool delay);

/* Dispatch at most one due message. Call from the ha_mqtt task only. */
void ha_mqtt_queue_process(void);

/* Drop every pending message, e.g. after losing the broker connection. */
void ha_mqtt_queue_clear(void);

/* Number of occupied slots; for diagnostics. */
size_t ha_mqtt_queue_pending(void);

/*
 * Implemented by L4 (ha_mqtt_bridge.cpp). Returns false when the entity behind
 * `oid_hash` no longer exists, which the queue treats as "drop silently".
 * Declared here so the queue never has to include any C++ or ESPHome header.
 */
bool ha_mqtt_dispatch(ha_mqtt_comp_t comp, uint32_t oid_hash,
                      ha_mqtt_msg_type_t type);

#ifdef __cplusplus
}
#endif
