#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize and register the /mqtt web configuration endpoint on the active web server.
 * This provides an independent Web page for MQTT & TLS configuration,
 * supporting direct certificate file selection and textarea editing.
 */
void ha_mqtt_web_init(void);

#ifdef __cplusplus
}
#endif

