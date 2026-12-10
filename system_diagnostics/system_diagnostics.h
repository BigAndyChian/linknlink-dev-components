#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SYSTEM_DIAGNOSTICS_DEFAULT_INTERVAL_MS 60000U

typedef void (*system_diagnostics_dump_callback_t)(void *context);

typedef struct {
    uint32_t interval_ms;
    system_diagnostics_dump_callback_t dump_complete_callback;
    void *callback_context;
} system_diagnostics_config_t;

/**
 * Start the low-priority diagnostics task. Calling this again updates the
 * interval/callback without creating a second task.
 */
esp_err_t system_diagnostics_start(const system_diagnostics_config_t *config);

/** Request an immediate dump from the diagnostics task. */
esp_err_t system_diagnostics_dump_now(void);

#ifdef __cplusplus
}
#endif
