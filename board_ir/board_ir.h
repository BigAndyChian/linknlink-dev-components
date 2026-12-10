#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_IR_MAX_DURATIONS 1280U

typedef void (*board_ir_receive_callback_t)(const int32_t *durations,
                                            size_t duration_count,
                                            uint32_t carrier_frequency_hz,
                                            void *context);

/** Initialize the new-board IR receiver on BOARD_PIN_IR_RECEIVE. */
esp_err_t board_ir_init(board_ir_receive_callback_t callback, void *context);

/** Enable or disable continuous carrier-aware IR reception. */
esp_err_t board_ir_receive_enable(bool enable);

/**
 * Transmit alternating carrier-on/carrier-off durations on BOARD_PIN_IR_SEND.
 * The first duration is carrier-on. The caller owns receive enable/disable policy.
 */
esp_err_t board_ir_transmit(const int32_t *durations, size_t duration_count,
                            uint32_t carrier_frequency_hz);

#ifdef __cplusplus
}
#endif
