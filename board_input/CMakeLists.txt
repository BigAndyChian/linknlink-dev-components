idf_component_register(
    SRCS "board_input.c"
    INCLUDE_DIRS "."
    REQUIRES board_pins esp_driver_gpio
)
