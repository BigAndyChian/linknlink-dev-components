#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Initialize esphome entities for HA MQTT parameters (text inputs, number, select, status sensor)
void ha_mqtt_entities_register(void);

// Update the MQTT connection status ("online"/"offline") from C code
void ha_mqtt_entities_status_update(void);

void ha_mqtt_entities_params_update(void);

#ifdef __cplusplus
}
#endif
