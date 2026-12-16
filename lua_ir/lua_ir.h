#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "ir_exports.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool pool_ready;
    bool origin_loaded;
    bool decode_loaded;
    size_t origin_bytes;
    size_t decode_bytes;
    uint32_t protocol_count;
    char protocol_name[32];
    char info_json[256];
} lua_ir_status_t;

typedef struct {
    bool decode_loaded;
    bool ir_matched;
    bool decoded_ok;
    char protocol_name[32];
    uint32_t irdata_count;
    uint32_t irdata[IRCOMPONENTSIZE];
    int state;
    int mode;
    int wind_speed;
    int wind_direct;
    int temperature;
} lua_ir_decode_result_t;

esp_err_t lua_ir_init(void);

/**
 * Load origin.lua and/or decode.lua into PSRAM-backed Lua VMs.
 * Pass NULL to keep the existing script for that slot; pass "" to unload it.
 */
esp_err_t lua_ir_load(const char *origin_lua, const char *decode_lua,
                      char *err_buf, size_t err_len);

void lua_ir_clear(void);

void lua_ir_get_status(lua_ir_status_t *out_status);

/**
 * Evaluate rmac_output(state, mode, speed, direct, temperature, key, freq)
 * using the currently loaded origin.lua.
 */
esp_err_t lua_ir_eval_tx(int state, int mode, int speed, int direct,
                         int temperature, int key, int freq_hz,
                         int32_t *out_durations, size_t max_durations,
                         size_t *out_count, uint32_t *out_freq_hz,
                         char *err_buf, size_t err_len);

/**
 * Decode raw IR durations using the currently loaded decode.lua
 * (ir_protocol + ir_parse_durations + get_air_paras).
 */
esp_err_t lua_ir_decode(const int32_t *durations, size_t count,
                        lua_ir_decode_result_t *out_res,
                        char *err_buf, size_t err_len);

#ifdef __cplusplus
}
#endif
