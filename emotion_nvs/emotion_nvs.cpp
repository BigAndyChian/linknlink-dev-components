#include "emotion_nvs.h"

#include <cstring>

#include <esp_log.h>
#include <esp_mac.h>
#include <esp_partition.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <sdkconfig.h>

namespace {
constexpr char kTag[] = "emotion_nvs";
constexpr char kDefaultNamespace[] = "product";
constexpr char kSystemNamespace[] = EMOTION_NVS_NS_SYSTEM;
bool s_system_partition_available = false;

const char *system_identity_partition()
{
    return s_system_partition_available ? EMOTION_NVS_SYSTEM_PARTITION
                                        : EMOTION_NVS_PRODUCT_PARTITION;
}

bool all_equal(const uint8_t *data, size_t size, uint8_t value)
{
    for (size_t index = 0; index < size; ++index) {
        if (data[index] != value) {
            return false;
        }
    }
    return true;
}

bool valid_base_mac(const uint8_t mac[6])
{
    return (mac[0] & 0x01U) == 0 && !all_equal(mac, 6, 0x00) && !all_equal(mac, 6, 0xFF);
}

esp_err_t init_partition(const char *label)
{
    esp_err_t err = nvs_flash_init_partition(label);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "reinitializing damaged NVS partition '%s'", label);
        err = nvs_flash_erase_partition(label);
        if (err == ESP_OK) {
            err = nvs_flash_init_partition(label);
        }
    }
    return err;
}

esp_err_t set_blob_on_partition(const char *partition, const char *namespace_name, const char *key,
                                const void *data, size_t size)
{
    if (key == nullptr || data == nullptr || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open_from_partition(partition, namespace_name, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, key, data, size);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    if (handle != 0) {
        nvs_close(handle);
    }
    return err;
}

esp_err_t get_blob_from_partition(const char *partition, const char *namespace_name, const char *key,
                                  void *data, size_t *size)
{
    if (key == nullptr || data == nullptr || size == nullptr || *size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open_from_partition(partition, namespace_name, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        err = nvs_get_blob(handle, key, data, size);
    }
    if (handle != 0) {
        nvs_close(handle);
    }
    return err;
}

esp_err_t delete_key_on_partition(const char *partition, const char *namespace_name, const char *key)
{
    if (key == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open_from_partition(partition, namespace_name, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_erase_key(handle, key);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
    }
    if (err == ESP_OK && handle != 0) {
        err = nvs_commit(handle);
    }
    if (handle != 0) {
        nvs_close(handle);
    }
    return err;
}

extern "C" esp_err_t emotion_nvs_init(void)
{
    esp_err_t err = init_partition(EMOTION_NVS_PRODUCT_PARTITION);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "failed to initialize '%s': %s", EMOTION_NVS_PRODUCT_PARTITION, esp_err_to_name(err));
        return err;
    }
#if CONFIG_EMOTION_JP_ENABLE
    /* JP 4MB tables have no u_kv_sys, and this SKU does not store mac_set or
     * License. Skip the dedicated factory-identity partition entirely. */
    s_system_partition_available = false;
    return ESP_OK;
#else
    err = init_partition(EMOTION_NVS_SYSTEM_PARTITION);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "failed to initialize '%s': %s", EMOTION_NVS_SYSTEM_PARTITION, esp_err_to_name(err));
        s_system_partition_available = false;
        return err;
    }
    s_system_partition_available = true;
    return ESP_OK;
#endif
}

extern "C" bool emotion_nvs_has_system_partition(void)
{
    return s_system_partition_available;
}

extern "C" esp_err_t emotion_nvs_apply_global_base_mac(void)
{
    uint8_t configured_mac[6] = {};
    size_t configured_size = sizeof(configured_mac);
    const esp_err_t read_err = emotion_nvs_system_get_blob(EMOTION_NVS_SYSTEM_KEY_MAC,
                                                            configured_mac, &configured_size);
    if (read_err == ESP_ERR_NVS_NOT_FOUND) {
        uint8_t active_mac[6] = {};
        const esp_err_t err = esp_read_mac(active_mac, ESP_MAC_BASE);
        if (err == ESP_OK) {
            ESP_LOGI(kTag, "mac_set is absent; using eFuse Base MAC %02X:%02X:%02X:%02X:%02X:%02X",
                     active_mac[0], active_mac[1], active_mac[2], active_mac[3], active_mac[4], active_mac[5]);
        }
        return err;
    }
    if (read_err != ESP_OK) {
        ESP_LOGE(kTag, "failed to read global mac_set: %s", esp_err_to_name(read_err));
        return read_err;
    }
    if (configured_size != sizeof(configured_mac) || !valid_base_mac(configured_mac)) {
        ESP_LOGW(kTag, "ignoring invalid global mac_set; using eFuse Base MAC");
        return ESP_OK;
    }

    esp_err_t err = esp_iface_mac_addr_set(configured_mac, ESP_MAC_BASE);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "failed to apply global Base MAC: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t active_mac[6] = {};
    err = esp_read_mac(active_mac, ESP_MAC_BASE);
    if (err != ESP_OK) {
        return err;
    }
    if (std::memcmp(active_mac, configured_mac, sizeof(active_mac)) != 0) {
        ESP_LOGE(kTag, "global Base MAC verification failed");
        return ESP_FAIL;
    }
    ESP_LOGI(kTag, "global Base MAC applied: %02X:%02X:%02X:%02X:%02X:%02X",
             active_mac[0], active_mac[1], active_mac[2], active_mac[3], active_mac[4], active_mac[5]);
    return ESP_OK;
}

extern "C" esp_err_t emotion_nvs_set_blob(const char *namespace_name, const char *key,
                                             const void *data, size_t size)
{
    return set_blob_on_partition(EMOTION_NVS_PRODUCT_PARTITION,
                                 namespace_name != nullptr ? namespace_name : kDefaultNamespace,
                                 key, data, size);
}

extern "C" esp_err_t emotion_nvs_get_blob(const char *namespace_name, const char *key,
                                             void *data, size_t *size)
{
    return get_blob_from_partition(EMOTION_NVS_PRODUCT_PARTITION,
                                   namespace_name != nullptr ? namespace_name : kDefaultNamespace,
                                   key, data, size);
}

extern "C" esp_err_t emotion_nvs_delete_key(const char *namespace_name, const char *key)
{
    return delete_key_on_partition(EMOTION_NVS_PRODUCT_PARTITION,
                                   namespace_name != nullptr ? namespace_name : kDefaultNamespace, key);
}

class SystemPartitionWriteGuard {
public:
    explicit SystemPartitionWriteGuard(const char *label)
    {
        if (label == nullptr || std::strcmp(label, EMOTION_NVS_SYSTEM_PARTITION) != 0) {
            return;
        }
        partition_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, label);
        if (partition_ == nullptr || !partition_->readonly) {
            return;
        }
        /* Factory identity lives in a readonly NVS partition so a factory reset
         * cannot erase it. ESP-IDF checks that flag on every NVS_READWRITE open
         * and again inside esp_partition_write_raw/erase_range. Clear it only
         * for this explicit identity write, then restore it before returning. */
        was_readonly_ = true;
        const_cast<esp_partition_t *>(partition_)->readonly = false;
    }

    ~SystemPartitionWriteGuard()
    {
        if (was_readonly_ && partition_ != nullptr) {
            const_cast<esp_partition_t *>(partition_)->readonly = true;
        }
    }

    SystemPartitionWriteGuard(const SystemPartitionWriteGuard &) = delete;
    SystemPartitionWriteGuard &operator=(const SystemPartitionWriteGuard &) = delete;

private:
    const esp_partition_t *partition_ = nullptr;
    bool was_readonly_ = false;
};

extern "C" esp_err_t emotion_nvs_system_set_blob(const char *key, const void *data, size_t size)
{
    const char *partition = system_identity_partition();
    SystemPartitionWriteGuard guard(partition);
    return set_blob_on_partition(partition, kSystemNamespace, key, data, size);
}

extern "C" esp_err_t emotion_nvs_system_get_blob(const char *key, void *data, size_t *size)
{
    return get_blob_from_partition(system_identity_partition(), kSystemNamespace, key, data, size);
}

extern "C" esp_err_t emotion_nvs_system_delete_key(const char *key)
{
    const char *partition = system_identity_partition();
    SystemPartitionWriteGuard guard(partition);
    return delete_key_on_partition(partition, kSystemNamespace, key);
}

extern "C" esp_err_t emotion_nvs_erase_product(void)
{
    return nvs_flash_erase_partition(EMOTION_NVS_PRODUCT_PARTITION);
}

extern "C" esp_err_t emotion_nvs_erase_system(void)
{
    if (!s_system_partition_available) {
        return ESP_OK;
    }
    return nvs_flash_erase_partition(EMOTION_NVS_SYSTEM_PARTITION);
}
}
