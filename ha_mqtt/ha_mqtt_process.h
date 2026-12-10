#ifndef __HA_MQTT_PROCESS_H__
#define __HA_MQTT_PROCESS_H__

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    QOS0,
    QOS1,
    QOS2,
    QOS3,
} MqttQos_t;

extern bool g_ha_mqtt_online;

void ha_mqtt_start(void);
void ha_mqtt_disconnect(void);

/* Retain is inferred from the topic (discovery / availability). Prefer
 * ha_mqtt_publish_ex when the caller already knows. */
void ha_mqtt_publish(const char *topic, const char *payload, int qos);
void ha_mqtt_publish_ex(const char *topic, const char *payload, int qos, bool retain);

void ha_mqtt_subscribe(const char *topic);
void ha_mqtt_unsubscribe(const char *topic);

#ifdef __cplusplus
}
#endif

#endif
