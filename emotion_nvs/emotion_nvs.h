#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <esp_err.h>

#include "emotion_nvs_keys.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EMOTION_NVS_SYSTEM_KEY_LICENSE EMOTION_NVS_KEY_LICENSE
#define EMOTION_NVS_SYSTEM_KEY_MAC EMOTION_NVS_KEY_MAC_SET

esp_err_t emotion_nvs_init(void);
/** True when the dedicated factory-identity partition exists. JP 4MB SKUs do
 * not use u_kv_sys, mac_set or License. */
bool emotion_nvs_has_system_partition(void);
/** Apply the valid mac_set value as ESP_MAC_BASE before Wi-Fi, BLE or Matter starts. */
esp_err_t emotion_nvs_apply_global_base_mac(void);
esp_err_t emotion_nvs_set_blob(const char *namespace_name, const char *key, const void *data, size_t size);
esp_err_t emotion_nvs_get_blob(const char *namespace_name, const char *key, void *data, size_t *size);
esp_err_t emotion_nvs_delete_key(const char *namespace_name, const char *key);
esp_err_t emotion_nvs_system_set_blob(const char *key, const void *data, size_t size);
esp_err_t emotion_nvs_system_get_blob(const char *key, void *data, size_t *size);
esp_err_t emotion_nvs_system_delete_key(const char *key);
esp_err_t emotion_nvs_erase_product(void);
esp_err_t emotion_nvs_erase_system(void);

#ifdef __cplusplus
}
#endif
