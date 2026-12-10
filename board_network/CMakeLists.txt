idf_component_register(
    SRCS "board_network.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_event esp_netif freertos log lwip
)
