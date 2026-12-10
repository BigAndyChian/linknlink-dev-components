file(GLOB HA_MQTT_SRCS "*.c" "*.cpp")

idf_component_register(
    SRCS ${HA_MQTT_SRCS}
    INCLUDE_DIRS "."
    REQUIRES
        gw_helper
        ha_mqtt_transport
        esphome_runtime
        board_settings
        board_network
        espressif__cjson
        espressif__mqtt
        freertos
        esp_timer
        esp_netif
        esp_wifi
        nvs_flash
)
