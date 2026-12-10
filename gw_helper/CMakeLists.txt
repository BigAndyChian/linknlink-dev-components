idf_component_register(
    SRCS "entity_strings.cpp" "app_util.c"
    INCLUDE_DIRS "."
    REQUIRES
        esphome_runtime
        board_kv
        nvs_flash
        espressif__cjson
        esp_wifi
        esp_netif
)
