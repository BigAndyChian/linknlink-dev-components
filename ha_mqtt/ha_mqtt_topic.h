#pragma once

/*
 * L2 - Topic / unique_id generation.
 *
 * This is the ONLY place that knows the MQTT topic layout. Nothing else in the
 * firmware may build a topic string by hand.
 *
 * Topics are keyed by the entity's object_id hash, not by the friendly name.
 * That is deliberate: BLE HID unpairing and A/C deletion destroy the entity
 * before the retained discovery document can be retracted, so UNCONFIG must
 * still be able to name the topic.
 *
 * Layout:
 *   discovery   homeassistant/<comp>/<mac>/<oid_hash>/config      (retained)
 *   available   <PREFIX>/<mac>/available                          (retained, also LWT)
 *   state       <PREFIX>/<mac>/<comp>/<oid_hash>/state
 *   command     <PREFIX>/<mac>/<comp>/<oid_hash>/set
 *   command+    <PREFIX>/<mac>/<comp>/<oid_hash>/<attr>/set       (climate)
 *
 * unique_id     <mac>_<oid_hash>
 *
 * A single device-wide availability topic is used on purpose: the MQTT LWT can
 * only carry one topic, so per-entity availability topics could never be
 * retired correctly when the device dies.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HA_MQTT_DISCOVERY_PREFIX "homeassistant"
#define HA_MQTT_TOPIC_PREFIX     "lnlink"
#define HA_MQTT_STATUS_TOPIC     "homeassistant/status"

#define HA_MQTT_OBJECT_ID_MAX 128U
#define HA_MQTT_TOPIC_MAX     192U
#define HA_MQTT_UNIQUE_ID_MAX 160U
#define HA_MQTT_ATTR_MAX       16U

#ifndef HA_MQTT_COMP_T_DEFINED
#define HA_MQTT_COMP_T_DEFINED
typedef enum {
    HA_MQTT_COMP_SENSOR = 0,
    HA_MQTT_COMP_BINARY_SENSOR,
    HA_MQTT_COMP_TEXT_SENSOR,
    HA_MQTT_COMP_TEXT,
    HA_MQTT_COMP_SWITCH,
    HA_MQTT_COMP_SELECT,
    HA_MQTT_COMP_NUMBER,
    HA_MQTT_COMP_BUTTON,
    HA_MQTT_COMP_EVENT,
    HA_MQTT_COMP_CLIMATE,
    HA_MQTT_COMP_LIGHT,
    HA_MQTT_COMP_COVER,
    HA_MQTT_COMP_UPDATE,
    HA_MQTT_COMP_MAX
} ha_mqtt_comp_t;
#endif

const char *ha_mqtt_comp_str(ha_mqtt_comp_t comp);

/* Lower-case hex of the board MAC, no separators. Never NULL. */
const char *ha_mqtt_mac_str(void);

/* All builders return false when any argument is invalid or the buffer is too
 * small; on failure `buf` is set to an empty string. */
bool ha_mqtt_topic_discovery(char *buf, size_t size, ha_mqtt_comp_t comp,
                             uint32_t oid_hash);
bool ha_mqtt_topic_state(char *buf, size_t size, ha_mqtt_comp_t comp,
                         uint32_t oid_hash);
/* `attr` NULL/empty -> ".../set". Otherwise ".../<attr>/set". */
bool ha_mqtt_topic_command(char *buf, size_t size, ha_mqtt_comp_t comp,
                           uint32_t oid_hash, const char *attr);
bool ha_mqtt_topic_available(char *buf, size_t size);
bool ha_mqtt_topic_device_available(char *buf, size_t size, uint32_t device_id);

/* extra_levels 0 -> "<PREFIX>/<mac>/+/+/set"
 * extra_levels 1 -> "<PREFIX>/<mac>/+/+/+/set" (climate attr commands). */
bool ha_mqtt_topic_command_wildcard(char *buf, size_t size, unsigned extra_levels);

/* "<mac>_<comp>_<oid_hash>" - stable across friendly-name changes and unique
 * across component types that happen to share a hash. */
bool ha_mqtt_unique_id(char *buf, size_t size, ha_mqtt_comp_t comp,
                       uint32_t oid_hash);

/* Device identifiers for the HA device registry. `device_id` of 0 means the
 * board itself; any other value denotes a sub-device (BLE HID remote, learned
 * A/C, ...) and yields "<mac>_<device_id>". */
bool ha_mqtt_device_identifier(char *buf, size_t size, uint32_t device_id);

/* Split a received command topic. `attr` receives the optional climate
 * attribute (empty for the default command). `attr` must hold at least
 * HA_MQTT_ATTR_MAX bytes. */
bool ha_mqtt_topic_parse_command(const char *topic, ha_mqtt_comp_t *comp,
                                 uint32_t *oid_hash, char *attr, size_t attr_size);

#ifdef __cplusplus
}
#endif
