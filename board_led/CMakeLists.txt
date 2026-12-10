idf_component_register(
    SRCS "board_led.c"
    INCLUDE_DIRS "."
    REQUIRES board_pins esp_driver_gpio freertos esp_timer
)
