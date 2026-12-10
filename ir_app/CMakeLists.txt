file(GLOB IR_SRCS "*.c" "*.cpp")

idf_component_register(
    SRCS ${IR_SRCS}
    INCLUDE_DIRS "."
    REQUIRES
        gw_helper
        board_ir
        board_led
        board_pins
        board_kv
        url_ota
        esphome_runtime
        espressif__cjson
        freertos
)
