idf_component_register(
    SRCS "emotion_event_bus.cpp"
    INCLUDE_DIRS "."
    REQUIRES freertos esp_timer heap log
)
