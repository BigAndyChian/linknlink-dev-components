idf_component_register(
    SRCS "ha_mqtt_transport.c"
    INCLUDE_DIRS "."
    REQUIRES mqtt freertos log esp_mm mbedtls esp-tls
)
