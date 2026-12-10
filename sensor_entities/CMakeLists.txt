idf_component_register(
    SRCS "key_entities.cpp" "network_status.c"
    INCLUDE_DIRS "." "include"
    REQUIRES
        gw_helper
        board_input
        board_network
        board_kv
        board_led
        esphome_runtime
        esp_wifi
        nvs_flash
        freertos
)
