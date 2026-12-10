#pragma once

#include <stdint.h>

#include <esp_err.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Exact legacy rebootAct/mqttParas layout used by the LinknLink APP. */
typedef struct {
    char account[65];
    char password[65];
    char URL[128];
    uint16_t portnumber;
} __attribute__((packed)) emotion_ha_mqtt_config_t;

typedef struct {
    float x_min;
    float x_max;
    float y_min;
    float y_max;
    float z_min;
    float z_max;
} emotion_radar_area_t;

typedef struct {
    uint8_t sensitivity;
    uint8_t trigger_speed;
    uint8_t install_mode;
    uint8_t auto_noise_area;
    uint8_t install_direction;
    uint16_t height;
    uint16_t delay_seconds;
    uint16_t delay_seconds1;
    uint16_t delay_seconds2;
    uint16_t delay_seconds3;
    uint16_t duration_seconds[4];
    uint16_t active_duration_seconds[4];
    uint32_t timeframe_minutes[6];
    float z_min;
    float z_max;
    emotion_radar_area_t noise_area[4];
    emotion_radar_area_t detect_area[4];
    uint16_t detect_grids[4][10];
} emotion_radar_config_t;

/** Load/save the legacy-compatible Home Assistant MQTT configuration. */
esp_err_t emotion_storage_load_mqtt_config(emotion_ha_mqtt_config_t *config);
esp_err_t emotion_storage_save_mqtt_config(const emotion_ha_mqtt_config_t *config);

/** Load/save the versioned current radar configuration. */
esp_err_t emotion_storage_load_radar_config(emotion_radar_config_t *config);
esp_err_t emotion_storage_save_radar_config(const emotion_radar_config_t *config);

/**
 * Overlay legacy perirhDev/rebootAct radar values onto *config.
 * The caller supplies defaults and remains responsible for semantic checks.
 */
esp_err_t emotion_storage_load_legacy_radar_config(emotion_radar_config_t *config);

typedef enum {
    EMOTION_PROVISION_MODE_LINKNLINK = 0,
    EMOTION_PROVISION_MODE_MATTER = 1,
} emotion_provision_mode_t;

/**
 * Load the reboot-selected provisioning stack.
 * Missing or invalid records return ESP_ERR_NOT_FOUND and do not write *mode.
 */
esp_err_t emotion_storage_load_provision_mode(emotion_provision_mode_t *mode);
esp_err_t emotion_storage_save_provision_mode(emotion_provision_mode_t mode);

#ifdef __cplusplus
}
#endif
