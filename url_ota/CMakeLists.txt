idf_component_register(
    SRCS "url_ota.c" "u_ota.c"
    INCLUDE_DIRS "."
    REQUIRES board_led esp_http_client esp_https_ota esp_event esp_system freertos log mbedtls
             bootloader_support esp_app_format esp_bootloader_format
)
