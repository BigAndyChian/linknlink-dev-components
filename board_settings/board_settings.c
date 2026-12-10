#include "board_settings.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "board_kv.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* These namespace/key strings preserve the deployed NVS layout. */
#define SETTINGS_NAMESPACE                "rebootAct"
#define KEY_MQTT                           "mqttParas"
#define KEY_MQTT_CA                        "mqttCaCert"
#define KEY_TEMPERATURE_DELTA              "shtUpTempDiff"
#define KEY_HUMIDITY_DELTA                 "shtUpHumDiff"
#define KEY_ILLUMINANCE_DELTA              "optUpLuxDiff"
#define KEY_CLIMATE_INTERVAL               "shtUpIntSec"
#define KEY_ILLUMINANCE_INTERVAL           "optUpIntSec"
#define KEY_LOG_MASK                       "log_out"

#define DEFAULT_TEMPERATURE_DELTA           10
#define DEFAULT_HUMIDITY_DELTA              10
#define DEFAULT_ILLUMINANCE_DELTA            5
#define DEFAULT_CLIMATE_INTERVAL_SECONDS   300
#define DEFAULT_ILLUMINANCE_INTERVAL_SECONDS 10

static const char *TAG = "board_settings";
static SemaphoreHandle_t s_lock;
static bool s_initialized;
static board_settings_mqtt_t s_mqtt;
static char *s_mqtt_ca_cert;
static size_t s_mqtt_ca_cert_len;
static int s_temperature_delta = DEFAULT_TEMPERATURE_DELTA;
static int s_humidity_delta = DEFAULT_HUMIDITY_DELTA;
static int s_illuminance_delta = DEFAULT_ILLUMINANCE_DELTA;
static int s_climate_interval = DEFAULT_CLIMATE_INTERVAL_SECONDS;
static int s_illuminance_interval = DEFAULT_ILLUMINANCE_INTERVAL_SECONDS;
static uint32_t s_log_mask;

static bool load_exact(const char *key, void *value, size_t expected_size)
{
    size_t stored_size = 0U;
    if (!board_kv_get(SETTINGS_NAMESPACE, key, NULL, &stored_size)) {
        return false;
    }
    if (stored_size != expected_size) {
        ESP_LOGW(TAG, "ignore setting '%s' with size %u (expected %u)", key,
                 (unsigned) stored_size, (unsigned) expected_size);
        return false;
    }
    return board_kv_get(SETTINGS_NAMESPACE, key, value, &stored_size);
}

static esp_err_t ensure_initialized(void)
{
    return s_initialized ? ESP_OK : board_settings_init();
}

esp_err_t board_settings_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }
    esp_err_t err = board_kv_init();
    if (err != ESP_OK) {
        return err;
    }
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    board_settings_mqtt_t mqtt = {0};
    int temperature_delta = DEFAULT_TEMPERATURE_DELTA;
    int humidity_delta = DEFAULT_HUMIDITY_DELTA;
    int illuminance_delta = DEFAULT_ILLUMINANCE_DELTA;
    int climate_interval = DEFAULT_CLIMATE_INTERVAL_SECONDS;
    int illuminance_interval = DEFAULT_ILLUMINANCE_INTERVAL_SECONDS;
    uint32_t log_mask = 0U;

    /* Load MQTT settings with backward compatibility for legacy 260-byte payload */
    size_t mqtt_sz = 0U;
    if (board_kv_get(SETTINGS_NAMESPACE, KEY_MQTT, NULL, &mqtt_sz)) {
        if (mqtt_sz == 260U) {
            /* Legacy layout without TLS fields */
            if (board_kv_get(SETTINGS_NAMESPACE, KEY_MQTT, &mqtt, &mqtt_sz)) {
                mqtt.use_tls = 0U;
                mqtt.tls_verify_mode = BOARD_SETTINGS_MQTT_TLS_VERIFY_NONE;
                mqtt.skip_cert_cn_check = 1U;
                mqtt.reserved = 0U;
            }
        } else if (mqtt_sz == sizeof(mqtt)) {
            (void) board_kv_get(SETTINGS_NAMESPACE, KEY_MQTT, &mqtt, &mqtt_sz);
        } else {
            ESP_LOGW(TAG, "ignore setting '%s' with invalid size %u", KEY_MQTT, (unsigned) mqtt_sz);
        }
    }

    (void) load_exact(KEY_TEMPERATURE_DELTA, &temperature_delta,
                      sizeof(temperature_delta));
    (void) load_exact(KEY_HUMIDITY_DELTA, &humidity_delta,
                      sizeof(humidity_delta));
    (void) load_exact(KEY_ILLUMINANCE_DELTA, &illuminance_delta,
                      sizeof(illuminance_delta));
    (void) load_exact(KEY_CLIMATE_INTERVAL, &climate_interval,
                      sizeof(climate_interval));
    (void) load_exact(KEY_ILLUMINANCE_INTERVAL, &illuminance_interval,
                      sizeof(illuminance_interval));
    (void) load_exact(KEY_LOG_MASK, &log_mask, sizeof(log_mask));
    mqtt.account[sizeof(mqtt.account) - 1U] = '\0';
    mqtt.password[sizeof(mqtt.password) - 1U] = '\0';
    mqtt.broker_url[sizeof(mqtt.broker_url) - 1U] = '\0';

    char *ca_cert = NULL;
    size_t ca_len = 0U;
    size_t ca_sz = 0U;
    if (board_kv_get(SETTINGS_NAMESPACE, KEY_MQTT_CA, NULL, &ca_sz) && ca_sz > 1U) {
        ca_cert = malloc(ca_sz);
        if (ca_cert != NULL) {
            if (board_kv_get(SETTINGS_NAMESPACE, KEY_MQTT_CA, ca_cert, &ca_sz) && ca_sz > 1U) {
                ca_cert[ca_sz - 1U] = '\0';
                ca_len = strlen(ca_cert);
                if (ca_len == 0U) {
                    free(ca_cert);
                    ca_cert = NULL;
                }
            } else {
                free(ca_cert);
                ca_cert = NULL;
            }
        } else {
            ESP_LOGW(TAG, "failed to allocate %u bytes for cached MQTT CA",
                     (unsigned) ca_sz);
        }
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_mqtt = mqtt;
    char *old_ca = s_mqtt_ca_cert;
    s_mqtt_ca_cert = ca_cert;
    s_mqtt_ca_cert_len = ca_len;
    s_temperature_delta = temperature_delta;
    s_humidity_delta = humidity_delta;
    s_illuminance_delta = illuminance_delta;
    s_climate_interval = climate_interval;
    s_illuminance_interval = illuminance_interval;
    s_log_mask = log_mask;
    s_initialized = true;
    xSemaphoreGive(s_lock);
    free(old_ca);
    return ESP_OK;
}

/* Cache the custom CA PEM in RAM so PSRAM-stack tasks (e.g. ha_mqtt) can read
 * it without invoking NVS/SPI flash operations while flash cache is disabled. */
static esp_err_t set_mqtt_ca_cache(const char *pem_cert, size_t str_len)
{
    char *copy = NULL;
    if (pem_cert != NULL && str_len > 0U) {
        copy = malloc(str_len + 1U);
        if (copy == NULL) {
            return ESP_ERR_NO_MEM;
        }
        memcpy(copy, pem_cert, str_len);
        copy[str_len] = '\0';
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    char *old = s_mqtt_ca_cert;
    s_mqtt_ca_cert = copy;
    s_mqtt_ca_cert_len = (copy != NULL) ? str_len : 0U;
    xSemaphoreGive(s_lock);

    free(old);
    return ESP_OK;
}

esp_err_t board_settings_set_mqtt(const board_settings_mqtt_t *settings)
{
    if (settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    board_settings_mqtt_t normalized = *settings;
    normalized.account[sizeof(normalized.account) - 1U] = '\0';
    normalized.password[sizeof(normalized.password) - 1U] = '\0';
    normalized.broker_url[sizeof(normalized.broker_url) - 1U] = '\0';
    if (!board_kv_set(SETTINGS_NAMESPACE, KEY_MQTT, &normalized,
                      sizeof(normalized))) {
        return ESP_FAIL;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_mqtt = normalized;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t board_settings_get_mqtt(board_settings_mqtt_t *settings)
{
    if (settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *settings = s_mqtt;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t board_settings_set_mqtt_ca_cert(const char *pem_cert)
{
    if (pem_cert == NULL || pem_cert[0] == '\0') {
        return board_settings_clear_mqtt_ca_cert();
    }
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    const size_t len = strlen(pem_cert) + 1U;
    if (!board_kv_set(SETTINGS_NAMESPACE, KEY_MQTT_CA, pem_cert, len)) {
        return ESP_FAIL;
    }
    return set_mqtt_ca_cache(pem_cert, len - 1U);
}

esp_err_t board_settings_get_mqtt_ca_cert(char *out_buf, size_t buf_size, size_t *out_len)
{
    if (out_buf == NULL || buf_size == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_mqtt_ca_cert == NULL || s_mqtt_ca_cert_len == 0U) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_NOT_FOUND;
    }
    if (s_mqtt_ca_cert_len + 1U > buf_size) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_NO_MEM;
    }
    memcpy(out_buf, s_mqtt_ca_cert, s_mqtt_ca_cert_len + 1U);
    if (out_len != NULL) {
        *out_len = s_mqtt_ca_cert_len;
    }
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t board_settings_clear_mqtt_ca_cert(void)
{
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    (void) board_kv_delete(SETTINGS_NAMESPACE, KEY_MQTT_CA);
    return set_mqtt_ca_cache(NULL, 0U);
}

bool board_settings_has_mqtt_ca_cert(size_t *out_len)
{
    if (ensure_initialized() != ESP_OK) {
        if (out_len != NULL) {
            *out_len = 0U;
        }
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool has = (s_mqtt_ca_cert != NULL && s_mqtt_ca_cert_len > 0U);
    if (out_len != NULL) {
        *out_len = has ? s_mqtt_ca_cert_len : 0U;
    }
    xSemaphoreGive(s_lock);
    return has;
}

#define DEFINE_INT_SETTING(NAME, KEY, STORAGE)                                 \
    esp_err_t board_settings_set_##NAME(int value)                             \
    {                                                                           \
        esp_err_t err = ensure_initialized();                                   \
        if (err != ESP_OK) {                                                    \
            return err;                                                         \
        }                                                                       \
        if (!board_kv_set(SETTINGS_NAMESPACE, KEY, &value, sizeof(value))) {    \
            return ESP_FAIL;                                                    \
        }                                                                       \
        xSemaphoreTake(s_lock, portMAX_DELAY);                                  \
        STORAGE = value;                                                        \
        xSemaphoreGive(s_lock);                                                 \
        return ESP_OK;                                                          \
    }                                                                           \
    int board_settings_get_##NAME(void)                                         \
    {                                                                           \
        if (ensure_initialized() != ESP_OK) {                                   \
            return STORAGE;                                                     \
        }                                                                       \
        xSemaphoreTake(s_lock, portMAX_DELAY);                                  \
        const int value = STORAGE;                                              \
        xSemaphoreGive(s_lock);                                                 \
        return value;                                                           \
    }

DEFINE_INT_SETTING(temperature_delta, KEY_TEMPERATURE_DELTA, s_temperature_delta)
DEFINE_INT_SETTING(humidity_delta, KEY_HUMIDITY_DELTA, s_humidity_delta)
DEFINE_INT_SETTING(illuminance_delta, KEY_ILLUMINANCE_DELTA, s_illuminance_delta)
DEFINE_INT_SETTING(climate_report_interval, KEY_CLIMATE_INTERVAL, s_climate_interval)
DEFINE_INT_SETTING(illuminance_report_interval, KEY_ILLUMINANCE_INTERVAL,
                   s_illuminance_interval)

esp_err_t board_settings_set_log_mask(uint32_t mask)
{
    esp_err_t err = ensure_initialized();
    if (err != ESP_OK) {
        return err;
    }
    if (!board_kv_set(SETTINGS_NAMESPACE, KEY_LOG_MASK, &mask, sizeof(mask))) {
        return ESP_FAIL;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_log_mask = mask;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

uint32_t board_settings_get_log_mask(void)
{
    if (ensure_initialized() != ESP_OK) {
        return s_log_mask;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t mask = s_log_mask;
    xSemaphoreGive(s_lock);
    return mask;
}
