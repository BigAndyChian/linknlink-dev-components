#pragma once

/*
 * L4 - ESPHome isolation layer.
 *
 * This is the ONLY header whose implementation touches the ESPHome API. When
 * ESPHome is upgraded, ha_mqtt_bridge.cpp is the single file expected to need
 * adjusting; ha_mqtt_topic.c, ha_mqtt_queue.c and ha_mqtt_process.c are plain C
 * and must stay free of ESPHome types.
 *
 * ESPHome interfaces relied upon (verified against the vendored tree):
 *   Application::get_sensors() / get_binary_sensors() / ... / get_devices()
 *   EntityBase::get_object_id_hash()
 *   EntityBase::get_object_id_to()       (get_object_id() is deprecated)
 *   EntityBase::get_name() / get_icon_to() / get_device_class_to()
 *   EntityBase::get_unit_of_measurement_ref() / get_entity_category()
 *   EntityBase::is_internal() / is_disabled_by_default() / get_device()
 */

#include <stdbool.h>
#include <stdint.h>

#include "ha_mqtt_queue.h"
#include "ha_mqtt_topic.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Queue a CONFIG for every registered, non-internal entity. Used when the
 * broker connects and when Home Assistant announces it came back online. */
void ha_mqtt_bridge_publish_all(void);

/* Retract discovery for every registered entity (device going offline for
 * good). Does not touch the entities themselves. */
void ha_mqtt_bridge_unpublish_all(void);

/* Announce the device as online on the shared availability topic. The matching
 * "offline" is delivered by the broker via the MQTT last will, or published
 * explicitly on a graceful disconnect. */
void ha_mqtt_bridge_publish_available(void);

/* Sub-device availability control */
void ha_mqtt_bridge_device_set_available(uint32_t device_id, bool available);
void ha_mqtt_bridge_device_remove(uint32_t device_id);

/* Hook for newly registered entities. Wired from EntityHelper::setup_callbacks().
 * No-op while the broker is down; ha_mqtt_bridge_publish_all() covers that. */
void ha_mqtt_bridge_notify_config(ha_mqtt_comp_t comp, uint32_t oid_hash);

/* Hook for entity state changes; queues a STATE message. Wired from
 * EntityHelper::setup_callbacks(). */
void ha_mqtt_bridge_notify_state(ha_mqtt_comp_t comp, uint32_t oid_hash);

/* Hook for entity teardown. Always queued (even offline) so the retained
 * discovery document is retracted on the next connect. Must be called BEFORE
 * the entity is deleted; only the hash is stored. */
void ha_mqtt_bridge_notify_unconfig(ha_mqtt_comp_t comp, uint32_t oid_hash);

/* Route an inbound command topic to the owning entity. The actual
 * EntityBase::control() / press() / make_call() runs on the ESPHome loop via
 * the scheduler; this function itself is safe to call from the ha_mqtt task. */
bool ha_mqtt_bridge_handle_command(const char *topic, const char *payload);

#ifdef __cplusplus
}
#endif
