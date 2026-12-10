#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Initialize the ESPHome Infrared Proxy component */
void ir_proxy_init(void);

/**
 * Called by board_ir receive callback to forward raw timings to
 * Home Assistant over the native ESPHome API.
 */
void ir_proxy_on_receive(const int32_t *durations, size_t count);

#ifdef __cplusplus
}
#endif

