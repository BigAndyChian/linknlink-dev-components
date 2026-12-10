#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_SETTINGS_MQTT_ACCOUNT_SIZE   65U
#define BOARD_SETTINGS_MQTT_PASSWORD_SIZE  65U
#define BOARD_SETTINGS_MQTT_URL_SIZE      128U

typedef enum {
    BOARD_SETTINGS_MQTT_TLS_VERIFY_NONE = 0,      /* Insecure / skip CA verification */
    BOARD_SETTINGS_MQTT_TLS_VERIFY_CA_BUNDLE = 1, /* Use ESP-IDF built-in x509 CA bundle */
    BOARD_SETTINGS_MQTT_TLS_VERIFY_CUSTOM_CA = 2, /* Use custom CA certificate in NVS */
} board_settings_mqtt_tls_verify_t;

typedef struct {
    char account[BOARD_SETTINGS_MQTT_ACCOUNT_SIZE];
    char password[BOARD_SETTINGS_MQTT_PASSWORD_SIZE];
    char broker_url[BOARD_SETTINGS_MQTT_URL_SIZE];
    uint16_t port;
    uint8_t use_tls;
    uint8_t tls_verify_mode;
    uint8_t skip_cert_cn_check;
    uint8_t reserved;
} __attribute__((packed)) board_settings_mqtt_t;

/** Load persisted settings and install defaults for values not yet stored. */
esp_err_t board_settings_init(void);

esp_err_t board_settings_set_mqtt(const board_settings_mqtt_t *settings);
esp_err_t board_settings_get_mqtt(board_settings_mqtt_t *settings);

esp_err_t board_settings_set_mqtt_ca_cert(const char *pem_cert);
esp_err_t board_settings_get_mqtt_ca_cert(char *out_buf, size_t buf_size, size_t *out_len);
esp_err_t board_settings_clear_mqtt_ca_cert(void);
bool board_settings_has_mqtt_ca_cert(size_t *out_len);

esp_err_t board_settings_set_temperature_delta(int delta);
int board_settings_get_temperature_delta(void);

esp_err_t board_settings_set_humidity_delta(int delta);
int board_settings_get_humidity_delta(void);

esp_err_t board_settings_set_illuminance_delta(int delta);
int board_settings_get_illuminance_delta(void);

esp_err_t board_settings_set_climate_report_interval(int interval_seconds);
int board_settings_get_climate_report_interval(void);

esp_err_t board_settings_set_illuminance_report_interval(int interval_seconds);
int board_settings_get_illuminance_report_interval(void);

esp_err_t board_settings_set_log_mask(uint32_t mask);
uint32_t board_settings_get_log_mask(void);

#ifdef __cplusplus
}
#endif
