#pragma once

#include <stdint.h>

#include <esp_err.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EMOTION_SHTXX_UNKNOWN = 0,
    EMOTION_SHT4X,
    EMOTION_SHT3X_44,
    EMOTION_SHTCX,
} emotion_shtxx_type_t;

typedef void (*emotion_shtxx_callback_t)(esp_err_t status, int32_t temperature_centi_c,
                                          int32_t humidity_centi_percent, void *user_data);

esp_err_t emotion_shtxx_init(void);
esp_err_t emotion_shtxx_read(int32_t *temperature_centi_c, int32_t *humidity_centi_percent);
emotion_shtxx_type_t emotion_shtxx_type(void);
void emotion_shtxx_mark_disconnected(void);

/**
 * Give GPIO19/20 back after a probe found no sensor, so USB Serial/JTAG can own
 * them for logging and factory AT commands. Only valid while no sensor has been
 * detected; a later emotion_shtxx_init() reclaims the pins.
 */
void emotion_shtxx_release_pins(void);

#ifdef __cplusplus
}
#endif
