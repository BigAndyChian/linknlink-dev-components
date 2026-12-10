set(radar_firmware_embed)
if(CONFIG_EMOTION_RADAR_EMBEDDED_FIRMWARE)
    if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/firmware/radar.bin")
        message(FATAL_ERROR
            "CONFIG_EMOTION_RADAR_EMBEDDED_FIRMWARE requires "
            "emotion_radar/firmware/radar.bin")
    endif()
    list(APPEND radar_firmware_embed EMBED_FILES "firmware/radar.bin")
endif()

idf_component_register(
    SRCS "emotion_radar.cpp" "emotion_radar_spi.cpp"
    INCLUDE_DIRS "."
    REQUIRES board_pins esp_driver_gpio esp_driver_spi esp_driver_uart freertos heap log emotion_event_bus emotion_nvs psram_ringbuf
    ${radar_firmware_embed}
)
