#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_heap_caps.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct psram_ringbuf psram_ringbuf_t;

typedef struct {
    size_t capacity;          /**< Ring capacity in bytes. Must be > 0. */
    uint32_t caps;            /**< Preferred heap caps. 0 => SPIRAM|8BIT then fallback. */
    bool allow_internal_fallback; /**< If preferred caps fail, retry with MALLOC_CAP_DEFAULT. */
    bool overwrite_oldest;    /**< When full: drop oldest bytes (true) or reject writes (false). */
    bool thread_safe;         /**< Protect with an internal mutex. */
} psram_ringbuf_config_t;

/** Default config helper: PSRAM-first, overwrite oldest, thread-safe. */
static inline psram_ringbuf_config_t psram_ringbuf_default_config(size_t capacity)
{
    psram_ringbuf_config_t cfg = {
        .capacity = capacity,
        .caps = 0,
        .allow_internal_fallback = true,
        .overwrite_oldest = true,
        .thread_safe = true,
    };
    return cfg;
}

psram_ringbuf_t *psram_ringbuf_create(const psram_ringbuf_config_t *config);
void psram_ringbuf_destroy(psram_ringbuf_t *rb);

size_t psram_ringbuf_write(psram_ringbuf_t *rb, const uint8_t *data, size_t size);
size_t psram_ringbuf_peek(psram_ringbuf_t *rb, uint8_t *data, size_t max_size);
size_t psram_ringbuf_read(psram_ringbuf_t *rb, uint8_t *data, size_t max_size);
size_t psram_ringbuf_consume(psram_ringbuf_t *rb, size_t size);
size_t psram_ringbuf_count(psram_ringbuf_t *rb);
size_t psram_ringbuf_capacity(psram_ringbuf_t *rb);
size_t psram_ringbuf_free_space(psram_ringbuf_t *rb);
void psram_ringbuf_clear(psram_ringbuf_t *rb);

#ifdef __cplusplus
}
#endif
