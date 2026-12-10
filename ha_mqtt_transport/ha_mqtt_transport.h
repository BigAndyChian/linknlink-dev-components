#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ha_mqtt_transport_connection_callback_t)(bool connected, void *context);
typedef void (*ha_mqtt_transport_message_callback_t)(const char *topic,
                                                      const char *payload,
                                                      void *context);

typedef struct {
    const char *uri;
    const char *username;
    const char *password;
    const char *client_id;
    /* Last will. Published by the broker when this client drops without a
     * clean DISCONNECT, which is the only way Home Assistant can learn about a
     * power cut. Leave lwt_topic NULL to disable. */
    const char *lwt_topic;
    const char *lwt_message;
    int lwt_qos;
    bool lwt_retain;

    /* TLS / SSL configuration */
    bool use_tls;
    bool use_crt_bundle;        /* Attach ESP-IDF x509 root CA bundle */
    bool skip_cert_cn_check;    /* Skip server certificate Common Name check */
    const char *ca_cert;        /* Custom CA certificate PEM (NULL if none) */
    size_t ca_cert_len;

    ha_mqtt_transport_connection_callback_t connection_callback;
    ha_mqtt_transport_message_callback_t message_callback;
    void *callback_context;
} ha_mqtt_transport_config_t;

esp_err_t ha_mqtt_transport_start(const ha_mqtt_transport_config_t *config);
esp_err_t ha_mqtt_transport_stop(void);
esp_err_t ha_mqtt_transport_reconnect(void);
bool ha_mqtt_transport_is_started(void);
bool ha_mqtt_transport_is_connected(void);

int ha_mqtt_transport_publish(const char *topic, const char *payload, int qos,
                              bool retain);
int ha_mqtt_transport_subscribe(const char *topic, int qos);
int ha_mqtt_transport_unsubscribe(const char *topic);

#ifdef __cplusplus
}
#endif
