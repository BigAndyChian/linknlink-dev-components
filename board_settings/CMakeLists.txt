idf_component_register(
    SRCS "board_settings.c"
    INCLUDE_DIRS "."
    REQUIRES board_kv freertos log
)
