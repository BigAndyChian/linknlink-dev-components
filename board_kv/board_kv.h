#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Labels are defined by partitions.csv and are part of the board contract. */
#define BOARD_KV_PARTITION_LABEL      "u_kv"
#define BOARD_KV_SYS_PARTITION_LABEL  "u_kv_sys"
#define BOARD_KV_SYS_NAMESPACE        "space_sys"

/* Persisted namespace/key names are part of the on-device data format. */
#define BOARD_KV_SYS_MAC_KEY                "mac_set"
#define BOARD_KV_SYS_MAC_SIZE               6U

#define BOARD_KV_APP_NAMESPACE              "dev_sys"
#define BOARD_KV_CONSOLE_LOG_LEVEL_KEY      "consoleL"
#define BOARD_KV_PRODUCT_FRAGMENT_KEY       "test_frag"

#define BOARD_KV_ZIGBEE_OTA_NAMESPACE       "zb_mod"
#define BOARD_KV_ZIGBEE_OTA_FAIL_KEY        "ota_fail"

#define BOARD_KV_BLE_HID_NAMESPACE          "bleHidDev"
#define BOARD_KV_BLE_HID_DEVICE_INFO_KEY    "devinfo"

#define BOARD_KV_IR_RAW_DATA_NAMESPACE      "irRawData"
#define BOARD_KV_IR_AC_INFO_NAMESPACE       "ir_ac_info"
#define BOARD_KV_RF_RAW_DATA_NAMESPACE      "rfRawData"

#define BOARD_KV_ZIGBEE_DEVICE_NAMESPACE    "zb_devs"

typedef void (*board_kv_ir_raw_data_cb_t)(const char *key, void *user_ctx);
typedef void (*board_kv_rf_raw_data_cb_t)(const char *key, void *user_ctx);

esp_err_t board_kv_init(void);
esp_err_t board_kv_sys_init(void);
esp_err_t board_kv_erase(void);
esp_err_t board_kv_sys_erase(void);

bool board_kv_set(const char *namespace_name, const char *key,
                  const void *data, size_t size);
bool board_kv_get(const char *namespace_name, const char *key,
                  void *data, size_t *size);
bool board_kv_delete(const char *namespace_name, const char *key);

bool board_kv_sys_set(const char *key, const void *data, size_t size);
bool board_kv_sys_get(const char *key, void *data, size_t *size);
bool board_kv_sys_delete(const char *key);

void board_kv_dump_stats(void);
size_t board_kv_free_size(void);

int board_kv_ir_raw_data_count_and_list(void);
void board_kv_ir_raw_data_iterate(board_kv_ir_raw_data_cb_t callback,
                                  void *user_ctx);
void board_kv_rf_raw_data_iterate(board_kv_rf_raw_data_cb_t callback,
                                  void *user_ctx);

typedef void (*board_kv_zigbee_device_cb_t)(const char *key, void *user_ctx);
void board_kv_zigbee_device_iterate(board_kv_zigbee_device_cb_t callback,
                                    void *user_ctx);

#ifdef __cplusplus
}
#endif
