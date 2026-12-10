#include "psram_ringbuf.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "psram_ringbuf";

struct psram_ringbuf {
    uint8_t *storage;
    size_t capacity;
    size_t head;
    size_t count;
    bool overwrite_oldest;
    bool thread_safe;
    SemaphoreHandle_t lock;
};

static bool lock_take(psram_ringbuf_t *rb)
{
    if (rb == NULL) {
        return false;
    }
    if (!rb->thread_safe) {
        return true;
    }
    if (rb->lock == NULL) {
        return false;
    }
    return xSemaphoreTake(rb->lock, portMAX_DELAY) == pdTRUE;
}

static void lock_give(psram_ringbuf_t *rb)
{
    if (rb != NULL && rb->thread_safe && rb->lock != NULL) {
        xSemaphoreGive(rb->lock);
    }
}

static void *alloc_with_policy(size_t size, uint32_t caps, bool allow_internal_fallback)
{
    uint32_t preferred = caps;
    if (preferred == 0U) {
        preferred = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    }

    void *ptr = heap_caps_malloc(size, preferred);
    if (ptr != NULL) {
        return ptr;
    }
    if (!allow_internal_fallback) {
        return NULL;
    }
    // Prefer 8-bit capable internal RAM as a fallback.
    ptr = heap_caps_malloc(size, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    if (ptr != NULL) {
        ESP_LOGW(TAG, "PSRAM alloc failed for %u bytes; fell back to internal RAM",
                 (unsigned) size);
        return ptr;
    }
    return heap_caps_malloc(size, MALLOC_CAP_DEFAULT);
}

psram_ringbuf_t *psram_ringbuf_create(const psram_ringbuf_config_t *config)
{
    if (config == NULL || config->capacity == 0U) {
        return NULL;
    }

    psram_ringbuf_t *rb = (psram_ringbuf_t *) alloc_with_policy(
        sizeof(*rb), config->caps, config->allow_internal_fallback);
    if (rb == NULL) {
        return NULL;
    }
    memset(rb, 0, sizeof(*rb));

    rb->storage = (uint8_t *) alloc_with_policy(config->capacity, config->caps,
                                                config->allow_internal_fallback);
    if (rb->storage == NULL) {
        heap_caps_free(rb);
        return NULL;
    }

    rb->capacity = config->capacity;
    rb->overwrite_oldest = config->overwrite_oldest;
    rb->thread_safe = config->thread_safe;
    if (rb->thread_safe) {
        rb->lock = xSemaphoreCreateMutex();
        if (rb->lock == NULL) {
            heap_caps_free(rb->storage);
            heap_caps_free(rb);
            return NULL;
        }
    }
    return rb;
}

void psram_ringbuf_destroy(psram_ringbuf_t *rb)
{
    if (rb == NULL) {
        return;
    }
    if (rb->lock != NULL) {
        vSemaphoreDelete(rb->lock);
        rb->lock = NULL;
    }
    if (rb->storage != NULL) {
        heap_caps_free(rb->storage);
        rb->storage = NULL;
    }
    heap_caps_free(rb);
}

size_t psram_ringbuf_write(psram_ringbuf_t *rb, const uint8_t *data, size_t size)
{
    if (rb == NULL || data == NULL || size == 0U || rb->storage == NULL || !lock_take(rb)) {
        return 0U;
    }

    size_t written = 0U;
    for (size_t i = 0; i < size; ++i) {
        if (rb->count == rb->capacity) {
            if (!rb->overwrite_oldest) {
                break;
            }
            rb->head = (rb->head + 1U) % rb->capacity;
            --rb->count;
        }
        const size_t tail = (rb->head + rb->count) % rb->capacity;
        rb->storage[tail] = data[i];
        ++rb->count;
        ++written;
    }

    lock_give(rb);
    return written;
}

size_t psram_ringbuf_peek(psram_ringbuf_t *rb, uint8_t *data, size_t max_size)
{
    if (rb == NULL || data == NULL || max_size == 0U || rb->storage == NULL || !lock_take(rb)) {
        return 0U;
    }

    const size_t size = rb->count < max_size ? rb->count : max_size;
    for (size_t i = 0; i < size; ++i) {
        data[i] = rb->storage[(rb->head + i) % rb->capacity];
    }

    lock_give(rb);
    return size;
}

size_t psram_ringbuf_consume(psram_ringbuf_t *rb, size_t size)
{
    if (rb == NULL || rb->storage == NULL || !lock_take(rb)) {
        return 0U;
    }

    if (size > rb->count) {
        size = rb->count;
    }
    rb->head = (rb->head + size) % rb->capacity;
    rb->count -= size;

    lock_give(rb);
    return size;
}

size_t psram_ringbuf_read(psram_ringbuf_t *rb, uint8_t *data, size_t max_size)
{
    const size_t n = psram_ringbuf_peek(rb, data, max_size);
    if (n > 0U) {
        (void) psram_ringbuf_consume(rb, n);
    }
    return n;
}

size_t psram_ringbuf_count(psram_ringbuf_t *rb)
{
    if (rb == NULL || !lock_take(rb)) {
        return 0U;
    }
    const size_t count = rb->count;
    lock_give(rb);
    return count;
}

size_t psram_ringbuf_capacity(psram_ringbuf_t *rb)
{
    return rb == NULL ? 0U : rb->capacity;
}

size_t psram_ringbuf_free_space(psram_ringbuf_t *rb)
{
    if (rb == NULL || !lock_take(rb)) {
        return 0U;
    }
    const size_t free_space = rb->capacity - rb->count;
    lock_give(rb);
    return free_space;
}

void psram_ringbuf_clear(psram_ringbuf_t *rb)
{
    if (rb == NULL || !lock_take(rb)) {
        return;
    }
    rb->head = 0U;
    rb->count = 0U;
    lock_give(rb);
}
