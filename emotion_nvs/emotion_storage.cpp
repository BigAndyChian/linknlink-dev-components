#include "emotion_storage.h"

#include <cstddef>
#include <cstring>

#include <nvs.h>

#include "emotion_nvs.h"

namespace {

constexpr uint32_t kRadarConfigMagic = 0x52414431;
constexpr uint32_t kRadarConfigVersion = 1;
static_assert(sizeof(emotion_ha_mqtt_config_t) == 260,
              "legacy rebootAct/mqttParas layout must remain stable");

struct __attribute__((packed)) saved_radar_config_t {
    uint32_t magic;
    uint32_t version;
    emotion_radar_config_t config;
};

struct __attribute__((packed)) legacy_radar_parameters_t {
    uint16_t height;
    uint8_t auto_noise_area;
    uint16_t detect_grids[4][10];
    uint8_t install_direction;
    uint16_t delay_seconds;
    uint16_t delay_seconds1;
    uint16_t delay_seconds2;
    uint16_t delay_seconds3;
    uint16_t duration_seconds[4];
    uint16_t active_duration_seconds[4];
    uint32_t timeframe_minutes[6];
};

struct __attribute__((packed)) legacy_peripheral_device_t {
    uint8_t did[16];
    uint8_t flag;
    uint8_t data[200];
    uint32_t upload_tick;
    uint8_t offline;
};

static_assert(sizeof(legacy_radar_parameters_t) == 132,
              "legacy Radar60GParas_t layout must remain stable");
static_assert(sizeof(legacy_peripheral_device_t) == 222,
              "legacy PeripheralDevice_t layout must remain stable");

bool terminated(const char *value, size_t capacity)
{
    return std::memchr(value, '\0', capacity) != nullptr;
}

} // namespace

extern "C" esp_err_t emotion_storage_load_mqtt_config(emotion_ha_mqtt_config_t *config)
{
    if (config == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    std::memset(config, 0, sizeof(*config));
    size_t size = sizeof(*config);
    const esp_err_t err = emotion_nvs_get_blob(EMOTION_NVS_NS_REBOOT_ACTION,
                                                EMOTION_NVS_KEY_MQTT_PARAMETERS,
                                                config, &size);
    if (err != ESP_OK) {
        return err;
    }
    if (size != sizeof(*config) || !terminated(config->URL, sizeof(config->URL)) ||
        !terminated(config->account, sizeof(config->account)) ||
        !terminated(config->password, sizeof(config->password))) {
        std::memset(config, 0, sizeof(*config));
        return ESP_ERR_INVALID_SIZE;
    }
    return config->URL[0] != '\0' && config->portnumber != 0 ? ESP_OK : ESP_ERR_INVALID_STATE;
}

extern "C" esp_err_t emotion_storage_save_mqtt_config(const emotion_ha_mqtt_config_t *config)
{
    if (config == nullptr || !terminated(config->URL, sizeof(config->URL)) ||
        !terminated(config->account, sizeof(config->account)) ||
        !terminated(config->password, sizeof(config->password))) {
        return ESP_ERR_INVALID_ARG;
    }
    return emotion_nvs_set_blob(EMOTION_NVS_NS_REBOOT_ACTION,
                                EMOTION_NVS_KEY_MQTT_PARAMETERS, config, sizeof(*config));
}

extern "C" esp_err_t emotion_storage_load_radar_config(emotion_radar_config_t *config)
{
    if (config == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    saved_radar_config_t saved = {};
    size_t size = sizeof(saved);
    const esp_err_t err = emotion_nvs_get_blob(EMOTION_NVS_NS_RADAR,
                                                EMOTION_NVS_KEY_RADAR_CONFIG,
                                                &saved, &size);
    if (err != ESP_OK) {
        return err;
    }
    if (size != sizeof(saved) || saved.magic != kRadarConfigMagic ||
        saved.version != kRadarConfigVersion) {
        return ESP_ERR_INVALID_SIZE;
    }
    *config = saved.config;
    return ESP_OK;
}

extern "C" esp_err_t emotion_storage_save_radar_config(const emotion_radar_config_t *config)
{
    if (config == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    const saved_radar_config_t saved = {
        .magic = kRadarConfigMagic,
        .version = kRadarConfigVersion,
        .config = *config,
    };
    return emotion_nvs_set_blob(EMOTION_NVS_NS_RADAR, EMOTION_NVS_KEY_RADAR_CONFIG,
                                &saved, sizeof(saved));
}

extern "C" esp_err_t emotion_storage_load_legacy_radar_config(emotion_radar_config_t *config)
{
    if (config == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    legacy_peripheral_device_t legacy = {};
    size_t size = sizeof(legacy);
    esp_err_t err = emotion_nvs_get_blob(EMOTION_NVS_NS_PERIPHERAL_DEVICE,
                                         EMOTION_NVS_KEY_PERIPHERAL_RADAR_60G,
                                         &legacy, &size);
    if (err != ESP_OK) {
        return err;
    }
    if (size != sizeof(legacy)) {
        return ESP_ERR_INVALID_SIZE;
    }

    legacy_radar_parameters_t parameters = {};
    static_assert(sizeof(parameters) <= sizeof(legacy.data));
    std::memcpy(&parameters, legacy.data, sizeof(parameters));
    config->height = parameters.height;
    config->auto_noise_area = parameters.auto_noise_area;
    config->install_direction = parameters.install_direction;
    config->delay_seconds = parameters.delay_seconds;
    config->delay_seconds1 = parameters.delay_seconds1;
    config->delay_seconds2 = parameters.delay_seconds2;
    config->delay_seconds3 = parameters.delay_seconds3;
    std::memcpy(config->duration_seconds, parameters.duration_seconds,
                sizeof(config->duration_seconds));
    std::memcpy(config->active_duration_seconds, parameters.active_duration_seconds,
                sizeof(config->active_duration_seconds));
    std::memcpy(config->timeframe_minutes, parameters.timeframe_minutes,
                sizeof(config->timeframe_minutes));
    std::memcpy(config->detect_grids, parameters.detect_grids, sizeof(config->detect_grids));

    size = sizeof(config->z_min);
    (void)emotion_nvs_get_blob(EMOTION_NVS_NS_REBOOT_ACTION, EMOTION_NVS_KEY_RADAR_Z_MIN,
                                &config->z_min, &size);
    size = sizeof(config->z_max);
    (void)emotion_nvs_get_blob(EMOTION_NVS_NS_REBOOT_ACTION, EMOTION_NVS_KEY_RADAR_Z_MAX,
                                &config->z_max, &size);
    return ESP_OK;
}

extern "C" esp_err_t emotion_storage_load_provision_mode(emotion_provision_mode_t *mode)
{
    if (mode == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t stored = 0;
    size_t size = sizeof(stored);
    const esp_err_t err = emotion_nvs_get_blob(EMOTION_NVS_NS_PROVISION,
                                                EMOTION_NVS_KEY_PROVISION_MODE,
                                                &stored, &size);
    if (err != ESP_OK) {
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_ERR_NOT_FOUND : err;
    }
    if (size != sizeof(stored) ||
        (stored != EMOTION_PROVISION_MODE_LINKNLINK && stored != EMOTION_PROVISION_MODE_MATTER)) {
        return ESP_ERR_NOT_FOUND;
    }
    *mode = static_cast<emotion_provision_mode_t>(stored);
    return ESP_OK;
}

extern "C" esp_err_t emotion_storage_save_provision_mode(emotion_provision_mode_t mode)
{
    if (mode != EMOTION_PROVISION_MODE_LINKNLINK && mode != EMOTION_PROVISION_MODE_MATTER) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t stored = static_cast<uint8_t>(mode);
    return emotion_nvs_set_blob(EMOTION_NVS_NS_PROVISION, EMOTION_NVS_KEY_PROVISION_MODE,
                                &stored, sizeof(stored));
}
