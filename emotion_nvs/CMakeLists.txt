idf_component_register(
    SRCS "emotion_nvs.cpp" "emotion_storage.cpp"
    INCLUDE_DIRS "."
    REQUIRES nvs_flash esp_partition esp_hw_support log
)
