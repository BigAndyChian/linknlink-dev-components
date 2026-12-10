#pragma once

#include <stdint.h>
#include <stdbool.h>

#include <esp_err.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*emotion_opt3004_event_callback_t)(esp_err_t status, int32_t lux, void *user_data);

/** Initialize and probe the OPT3004 on the product GPIOs. */
esp_err_t emotion_opt3004_init(void);

/** Return whether the OPT3004 probe completed successfully. */
bool emotion_opt3004_is_initialized(void);

/** Reapply continuous-conversion mode after repeated read failures. */
esp_err_t emotion_opt3004_reconfigure(void);

/** Read one sample using the source-firmware register conversion. */
esp_err_t emotion_opt3004_read_lux(int32_t *lux);

#ifdef __cplusplus
}
#endif
