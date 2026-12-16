#include <stddef.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "multi_heap.h"

#include "lua_psram_pool.h"

/* The 2 MB module only exposes about 966 KB to the heap, and the
 * diagnostic ring may already own 512 KB. Prefer 384 KB, but accept the
 * largest aligned block that still leaves room for both IR Lua states. */
#define LUA_PSRAM_POOL_PREFERRED (384U * 1024U)
#define LUA_PSRAM_POOL_MINIMUM   (256U * 1024U)

static const char *TAG = "LUA_POOL";
static uint8_t *s_pool;
static multi_heap_handle_t s_heap;
static size_t s_pool_bytes;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE s_init_lock = portMUX_INITIALIZER_UNLOCKED;

static void pool_log_failure(size_t nsize)
{
    if (!s_heap) {
        ESP_LOGE(TAG, "alloc %u failed: arena not ready", (unsigned)nsize);
    }
}

bool LuaPsramPoolInit(void)
{
    uint8_t *pool = NULL;
    multi_heap_handle_t heap = NULL;
    size_t want = LUA_PSRAM_POOL_MINIMUM;

    if (s_heap) {
        return true;
    }

    /* heap_caps_malloc may take locks and must not run inside a critical section. */
    /* Fixed 256 KB leaves contiguous PSRAM for Wi-Fi, MQTT and logs. */
    pool = heap_caps_malloc(want, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pool) {
        heap = multi_heap_register(pool, want);
    }

    portENTER_CRITICAL(&s_init_lock);
    if (s_heap) {
        portEXIT_CRITICAL(&s_init_lock);
        if (pool) {
            heap_caps_free(pool);
        }
        return true;
    }
    if (heap) {
        s_pool = pool;
        s_pool_bytes = want;
        s_heap = heap;
        pool = NULL;
    }
    portEXIT_CRITICAL(&s_init_lock);

    if (!s_heap) {
        if (pool && !heap) {
            heap_caps_free(pool);
            ESP_LOGE(TAG, "PSRAM arena register failed");
        } else {
            ESP_LOGE(TAG, "PSRAM arena alloc failed: want=%u largest=%u",
                     (unsigned)want,
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        }
        return false;
    }
    ESP_LOGI(TAG, "IR Lua PSRAM arena ready: %u bytes", (unsigned)s_pool_bytes);
    return true;
}

void *LuaPsramPoolAlloc(void *ptr, size_t nsize)
{
    void *result = NULL;
    multi_heap_info_t info;
    bool failed = false;

    if (!LuaPsramPoolInit()) {
        if (nsize != 0) {
            pool_log_failure(nsize);
        }
        return NULL;
    }

    portENTER_CRITICAL(&s_lock);
    if (nsize == 0) {
        if (ptr) {
            multi_heap_free(s_heap, ptr);
        }
        result = NULL;
    } else {
        result = multi_heap_realloc(s_heap, ptr, nsize);
        if (!result) {
            multi_heap_get_info(s_heap, &info);
            failed = true;
        }
    }
    portEXIT_CRITICAL(&s_lock);

    if (failed) {
        ESP_LOGE(TAG,
                 "alloc %u failed: free=%u largest=%u allocated=%u blocks=%u/%u",
                 (unsigned)nsize,
                 (unsigned)info.total_free_bytes,
                 (unsigned)info.largest_free_block,
                 (unsigned)info.total_allocated_bytes,
                 (unsigned)info.allocated_blocks,
                 (unsigned)info.total_blocks);
    }
    return result;
}
