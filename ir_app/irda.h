#ifndef __IRDA_H__
#define __IRDA_H__


#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RAW_MAX_LEN                 1000

typedef struct {
    uint32_t carrier_frequency;
    uint16_t length;
    char name[128];
    int32_t raw_timings[RAW_MAX_LEN];
} ir_raw_esphome_t;

void irda_init(void);

void irda_learn_set(bool sw);

void irda_learn_timeout_check(void);

void irda_learn_name_set(const char *name);

void irda_last_learned_clear(void);

bool irda_last_learned_get(int32_t *durations, size_t max_durations,
                           size_t *out_count, uint32_t *out_frequency_hz);

bool irda_send_raw(const int32_t *durations, size_t duration_count,
                 uint32_t carrier_frequency_hz);

bool irda_product_test(void);

#ifdef __cplusplus
}
#endif

#endif
