idf_component_register(
    SRCS "board_kv.c"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash esp_partition log
)
