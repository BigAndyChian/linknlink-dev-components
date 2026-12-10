idf_component_register(
    SRCS "emotion_opt3004.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_gpio esp_driver_i2c freertos
)
