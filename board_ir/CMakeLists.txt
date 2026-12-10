idf_component_register(
    SRCS "board_ir.c"
    INCLUDE_DIRS "."
    REQUIRES
        board_pins
        esp_driver_gpio
        esp_driver_ledc
        esp_timer
        esp_rom
        freertos
)
