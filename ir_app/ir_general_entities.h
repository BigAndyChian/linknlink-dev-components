#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register general IR (TV, fan, etc.) ESPHome entities, text input, and restore saved keys. */
void ir_general_entities_register(void);

/** Invoked by irda.c when an IR key has been learned and saved. */
void ir_general_notify_learned(const char *learned_name, uint32_t frequency_hz, size_t count);

/** Invoked by irda.c when IR learning times out. */
void ir_general_notify_timeout(void);

/** Invoked when general IR learning is cancelled (e.g. by AC learning). */
void ir_general_notify_cancel(void);

#ifdef __cplusplus
}
#endif

