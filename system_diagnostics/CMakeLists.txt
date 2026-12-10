idf_component_register(
    SRCS "system_diagnostics.c"
    INCLUDE_DIRS "."
    REQUIRES
        board_kv
        board_network
        esp_wifi
        esp_system
        freertos
        heap
        log
)
