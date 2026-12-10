#include "board_kv.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "board_kv";
static bool s_partition_initialized;
static bool s_sys_partition_initialized;

static bool valid_blob_args(const char *namespace_name, const char *key,
                            const void *data, size_t size)
{
    return namespace_name != NULL && namespace_name[0] != '\0' &&
           key != NULL && key[0] != '\0' && (data != NULL || size == 0U);
}

static esp_err_t init_partition(const char *partition_label)
{
    esp_err_t err = nvs_flash_init_partition(partition_label);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "repairing NVS partition '%s' (%s)", partition_label,
                 esp_err_to_name(err));
        err = nvs_flash_erase_partition(partition_label);
        if (err == ESP_OK) {
            err = nvs_flash_init_partition(partition_label);
        }
    }
    return err;
}

static bool open_namespace(const char *partition_label, const char *namespace_name,
                           nvs_open_mode_t mode, nvs_handle_t *handle)
{
    if (partition_label == NULL || namespace_name == NULL || handle == NULL) {
        return false;
    }
    *handle = 0;
    const esp_err_t err = nvs_open_from_partition(partition_label, namespace_name,
                                                   mode, handle);
    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "open %s/%s failed: %s", partition_label, namespace_name,
                     esp_err_to_name(err));
        }
        return false;
    }
    return true;
}

static bool set_blob(const char *partition_label, const char *namespace_name,
                     const char *key, const void *data, size_t size)
{
    if (!valid_blob_args(namespace_name, key, data, size)) {
        return false;
    }
    nvs_handle_t handle = 0;
    if (!open_namespace(partition_label, namespace_name, NVS_READWRITE, &handle)) {
        return false;
    }
    esp_err_t err = nvs_set_blob(handle, key, data, size);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set %s/%s failed: %s", namespace_name, key,
                 esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool get_blob(const char *partition_label, const char *namespace_name,
                     const char *key, void *data, size_t *size)
{
    /* A NULL data pointer with a zero length is the standard NVS size query. */
    if (namespace_name == NULL || key == NULL || size == NULL ||
        (data == NULL && *size != 0U)) {
        return false;
    }
    nvs_handle_t handle = 0;
    if (!open_namespace(partition_label, namespace_name, NVS_READONLY, &handle)) {
        return false;
    }
    const esp_err_t err = nvs_get_blob(handle, key, data, size);
    nvs_close(handle);
    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "get %s/%s failed: %s", namespace_name, key,
                     esp_err_to_name(err));
        }
        return false;
    }
    return true;
}

static bool delete_key(const char *partition_label, const char *namespace_name,
                       const char *key)
{
    if (namespace_name == NULL || key == NULL || key[0] == '\0') {
        return false;
    }
    nvs_handle_t handle = 0;
    if (!open_namespace(partition_label, namespace_name, NVS_READWRITE, &handle)) {
        return false;
    }
    esp_err_t err = nvs_erase_key(handle, key);
    if (err == ESP_OK) {
        /* nvs_erase_key is transactional only after commit. */
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "delete %s/%s failed: %s", namespace_name, key,
                 esp_err_to_name(err));
        return false;
    }
    return true;
}

static void log_partition(const char *label)
{
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    if (partition == NULL) {
        ESP_LOGE(TAG, "partition '%s' not found", label);
        return;
    }
    ESP_LOGI(TAG, "partition %s: %lu bytes, encrypted=%s", label,
             (unsigned long) partition->size, partition->encrypted ? "yes" : "no");
}

esp_err_t board_kv_init(void)
{
    if (s_partition_initialized) {
        return ESP_OK;
    }
    const esp_err_t err = init_partition(BOARD_KV_PARTITION_LABEL);
    if (err == ESP_OK) {
        s_partition_initialized = true;
        log_partition(BOARD_KV_PARTITION_LABEL);
    }
    return err;
}

esp_err_t board_kv_sys_init(void)
{
    if (s_sys_partition_initialized) {
        return ESP_OK;
    }
    const esp_err_t err = init_partition(BOARD_KV_SYS_PARTITION_LABEL);
    if (err == ESP_OK) {
        s_sys_partition_initialized = true;
        log_partition(BOARD_KV_SYS_PARTITION_LABEL);
    }
    return err;
}

esp_err_t board_kv_erase(void)
{
    esp_err_t err = nvs_flash_erase_partition(BOARD_KV_PARTITION_LABEL);
    if (err == ESP_OK) {
        err = nvs_flash_init_partition(BOARD_KV_PARTITION_LABEL);
        s_partition_initialized = err == ESP_OK;
    }
    return err;
}

esp_err_t board_kv_sys_erase(void)
{
    esp_err_t err = nvs_flash_erase_partition(BOARD_KV_SYS_PARTITION_LABEL);
    if (err == ESP_OK) {
        err = nvs_flash_init_partition(BOARD_KV_SYS_PARTITION_LABEL);
        s_sys_partition_initialized = err == ESP_OK;
    }
    return err;
}

bool board_kv_set(const char *namespace_name, const char *key,
                  const void *data, size_t size)
{
    return set_blob(BOARD_KV_PARTITION_LABEL, namespace_name, key, data, size);
}

bool board_kv_get(const char *namespace_name, const char *key,
                  void *data, size_t *size)
{
    return get_blob(BOARD_KV_PARTITION_LABEL, namespace_name, key, data, size);
}

bool board_kv_delete(const char *namespace_name, const char *key)
{
    return delete_key(BOARD_KV_PARTITION_LABEL, namespace_name, key);
}

bool board_kv_sys_set(const char *key, const void *data, size_t size)
{
    return set_blob(BOARD_KV_SYS_PARTITION_LABEL, BOARD_KV_SYS_NAMESPACE,
                    key, data, size);
}

bool board_kv_sys_get(const char *key, void *data, size_t *size)
{
    return get_blob(BOARD_KV_SYS_PARTITION_LABEL, BOARD_KV_SYS_NAMESPACE,
                    key, data, size);
}

bool board_kv_sys_delete(const char *key)
{
    return delete_key(BOARD_KV_SYS_PARTITION_LABEL, BOARD_KV_SYS_NAMESPACE, key);
}

void board_kv_dump_stats(void)
{
    nvs_stats_t stats;
    const esp_err_t err = nvs_get_stats(BOARD_KV_PARTITION_LABEL, &stats);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "get stats failed: %s", esp_err_to_name(err));
        return;
    }
    if (esp_log_level_get(TAG) >= ESP_LOG_INFO) {
        ESP_LOGI(TAG, "%s stats: total=%lu used=%lu free=%lu available=%lu namespaces=%lu",
               BOARD_KV_PARTITION_LABEL, (unsigned long) stats.total_entries,
               (unsigned long) stats.used_entries, (unsigned long) stats.free_entries,
               (unsigned long) stats.available_entries,
               (unsigned long) stats.namespace_count);
    }
}

size_t board_kv_free_size(void)
{
    nvs_stats_t stats;
    if (nvs_get_stats(BOARD_KV_PARTITION_LABEL, &stats) != ESP_OK) {
        return 0U;
    }
    return (size_t) stats.available_entries * 32U;
}

int board_kv_ir_raw_data_count_and_list(void)
{
    nvs_iterator_t iterator = NULL;
    esp_err_t err = nvs_entry_find(BOARD_KV_PARTITION_LABEL,
                                   BOARD_KV_IR_RAW_DATA_NAMESPACE,
                                   NVS_TYPE_BLOB, &iterator);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return 0;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "find IR data failed: %s", esp_err_to_name(err));
        return 0;
    }

    int count = 0;
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(iterator, &info);
        ESP_LOGI(TAG, "IR key[%d] '%s'", count + 1, info.key);
        ++count;
        err = nvs_entry_next(&iterator);
    }
    if (iterator != NULL) {
        nvs_release_iterator(iterator);
    }
    return count;
}

void board_kv_ir_raw_data_iterate(board_kv_ir_raw_data_cb_t callback,
                                  void *user_ctx)
{
    if (callback == NULL) {
        return;
    }
    nvs_iterator_t iterator = NULL;
    esp_err_t err = nvs_entry_find(BOARD_KV_PARTITION_LABEL,
                                   BOARD_KV_IR_RAW_DATA_NAMESPACE,
                                   NVS_TYPE_BLOB, &iterator);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(iterator, &info);
        callback(info.key, user_ctx);
        err = nvs_entry_next(&iterator);
    }
    if (iterator != NULL) {
        nvs_release_iterator(iterator);
    }
}

void board_kv_rf_raw_data_iterate(board_kv_rf_raw_data_cb_t callback,
                                  void *user_ctx)
{
    if (callback == NULL) {
        return;
    }
    nvs_iterator_t iterator = NULL;
    esp_err_t err = nvs_entry_find(BOARD_KV_PARTITION_LABEL,
                                   BOARD_KV_RF_RAW_DATA_NAMESPACE,
                                   NVS_TYPE_BLOB, &iterator);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(iterator, &info);
        callback(info.key, user_ctx);
        err = nvs_entry_next(&iterator);
    }
    if (iterator != NULL) {
        nvs_release_iterator(iterator);
    }
}

void board_kv_zigbee_device_iterate(board_kv_zigbee_device_cb_t callback,
                                    void *user_ctx)
{
    if (callback == NULL) {
        return;
    }
    nvs_iterator_t iterator = NULL;
    esp_err_t err = nvs_entry_find(BOARD_KV_PARTITION_LABEL,
                                   BOARD_KV_ZIGBEE_DEVICE_NAMESPACE,
                                   NVS_TYPE_BLOB, &iterator);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(iterator, &info);
        callback(info.key, user_ctx);
        err = nvs_entry_next(&iterator);
    }
    if (iterator != NULL) {
        nvs_release_iterator(iterator);
    }
}
