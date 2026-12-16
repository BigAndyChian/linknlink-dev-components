#include "lua_ir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "ir_types.h"
#include "lauxlib.h"
#include "lua.h"
#include "lua_psram_pool.h"
#include "lualib.h"

static const char *TAG = "lua_ir";

static SemaphoreHandle_t s_lua_lock;
static lua_State *s_origin_L;
static lua_State *s_decode_L;
static IR_PROTOCOL *s_decode_protocols;
static uint32_t s_decode_protocol_count;
static size_t s_origin_bytes;
static size_t s_decode_bytes;
static char s_info_json[256];
static char s_protocol_name[32];

static void set_err(char *err_buf, size_t err_len, const char *msg)
{
    if (err_buf != NULL && err_len > 0) {
        snprintf(err_buf, err_len, "%s", msg != NULL ? msg : "error");
    }
}

static void close_lua_state(lua_State **pL)
{
    if (pL != NULL && *pL != NULL) {
        lua_settop(*pL, 0);
        lua_close(*pL);
        *pL = NULL;
    }
}

static lua_State *compile_lua_script(const char *code, size_t len,
                                     const char *chunk_name,
                                     char *err_buf, size_t err_len)
{
    if (!LuaPsramPoolInit()) {
        set_err(err_buf, err_len, "Lua PSRAM pool init failed");
        return NULL;
    }
    lua_State *L = luaL_newstate();
    if (L == NULL) {
        set_err(err_buf, err_len, "luaL_newstate failed (out of PSRAM pool)");
        return NULL;
    }
    luaL_openlibs(L);

    if (luaL_loadbuffer(L, code, len, chunk_name) != LUA_OK ||
        lua_pcall(L, 0, 0, 0) != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        set_err(err_buf, err_len, msg != NULL ? msg : "lua syntax/load error");
        close_lua_state(&L);
        return NULL;
    }
    return L;
}

static bool extract_ir_protocols(lua_State *L, IR_PROTOCOL **out_protos,
                                 uint32_t *out_count, char *out_name,
                                 size_t out_name_len,
                                 char *err_buf, size_t err_len)
{
    const size_t words_per_proto = sizeof(IR_PROTOCOL) / sizeof(uint32_t);
    lua_settop(L, 0);
    lua_getglobal(L, "ir_protocol");
    if (!lua_istable(L, -1)) {
        lua_settop(L, 0);
        set_err(err_buf, err_len, "decode.lua missing ir_protocol table");
        return false;
    }

    const lua_Integer word_count = luaL_len(L, -1);
    uint32_t proto_count = 0;
    for (size_t off = 0; off + words_per_proto <= (size_t) word_count;
         off += words_per_proto) {
        lua_rawgeti(L, -1, (lua_Integer) (off + 1U));
        const lua_Integer sz = lua_tointeger(L, -1);
        lua_pop(L, 1);
        if (sz != (lua_Integer) sizeof(IR_PROTOCOL)) {
            break;
        }
        ++proto_count;
    }

    if (proto_count == 0) {
        lua_settop(L, 0);
        set_err(err_buf, err_len, "invalid ir_protocol layout or size mismatch");
        return false;
    }

    IR_PROTOCOL *protos = (IR_PROTOCOL *) heap_caps_calloc(
        proto_count, sizeof(IR_PROTOCOL), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (protos == NULL) {
        protos = (IR_PROTOCOL *) calloc(proto_count, sizeof(IR_PROTOCOL));
    }
    if (protos == NULL) {
        lua_settop(L, 0);
        set_err(err_buf, err_len, "out of memory for IR_PROTOCOL");
        return false;
    }

    uint32_t *words = (uint32_t *) protos;
    for (size_t i = 0; i < (size_t) proto_count * words_per_proto; ++i) {
        lua_rawgeti(L, -1, (lua_Integer) (i + 1U));
        if (!lua_isinteger(L, -1)) {
            lua_pop(L, 1);
            free(protos);
            lua_settop(L, 0);
            set_err(err_buf, err_len, "non-integer in ir_protocol table");
            return false;
        }
        words[i] = (uint32_t) lua_tointeger(L, -1);
        lua_pop(L, 1);
    }
    lua_settop(L, 0);

    if (!ir_load_protocols(protos, proto_count * (uint32_t) sizeof(IR_PROTOCOL))) {
        free(protos);
        set_err(err_buf, err_len, "ir_load_protocols validation failed");
        return false;
    }

    *out_protos = protos;
    *out_count = proto_count;
    if (out_name != NULL && out_name_len > 0) {
        snprintf(out_name, out_name_len, "%.*s",
                 (int) sizeof(protos[0].name), protos[0].name);
    }
    return true;
}

esp_err_t lua_ir_init(void)
{
    if (s_lua_lock == NULL) {
        s_lua_lock = xSemaphoreCreateMutex();
        if (s_lua_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (!LuaPsramPoolInit()) {
        ESP_LOGW(TAG, "Lua PSRAM pool init deferred/failed");
    }
    return ESP_OK;
}

esp_err_t lua_ir_load(const char *origin_lua, const char *decode_lua,
                      char *err_buf, size_t err_len)
{
    if (s_lua_lock == NULL && lua_ir_init() != ESP_OK) {
        set_err(err_buf, err_len, "lua mutex init failed");
        return ESP_ERR_NO_MEM;
    }

    if (xSemaphoreTake(s_lua_lock, pdMS_TO_TICKS(5000)) != pdTRUE) {
        set_err(err_buf, err_len, "lua busy");
        return ESP_ERR_TIMEOUT;
    }

    lua_State *new_origin = NULL;
    size_t new_origin_bytes = s_origin_bytes;
    char new_info_json[256];
    strlcpy(new_info_json, s_info_json, sizeof(new_info_json));
    bool replace_origin = false;

    if (origin_lua != NULL) {
        replace_origin = true;
        if (origin_lua[0] == '\0') {
            new_origin = NULL;
            new_origin_bytes = 0;
            new_info_json[0] = '\0';
        } else {
            const size_t olen = strlen(origin_lua);
            new_origin = compile_lua_script(origin_lua, olen, "origin.lua",
                                            err_buf, err_len);
            if (new_origin == NULL) {
                xSemaphoreGive(s_lua_lock);
                return ESP_ERR_INVALID_ARG;
            }
            lua_getglobal(new_origin, "rmac_output");
            if (!lua_isfunction(new_origin, -1)) {
                close_lua_state(&new_origin);
                set_err(err_buf, err_len, "origin.lua missing rmac_output()");
                xSemaphoreGive(s_lua_lock);
                return ESP_ERR_INVALID_ARG;
            }
            lua_settop(new_origin, 0);

            new_info_json[0] = '\0';
            lua_getglobal(new_origin, "rmac_information");
            if (lua_isfunction(new_origin, -1)) {
                if (lua_pcall(new_origin, 0, 1, 0) == LUA_OK) {
                    const char *info = lua_tostring(new_origin, -1);
                    if (info != NULL) {
                        strlcpy(new_info_json, info, sizeof(new_info_json));
                    }
                }
            }
            lua_settop(new_origin, 0);
            new_origin_bytes = olen;
        }
    }

    lua_State *new_decode = NULL;
    IR_PROTOCOL *new_protos = NULL;
    uint32_t new_proto_count = 0;
    size_t new_decode_bytes = s_decode_bytes;
    char new_proto_name[32];
    strlcpy(new_proto_name, s_protocol_name, sizeof(new_proto_name));
    bool replace_decode = false;

    if (decode_lua != NULL) {
        replace_decode = true;
        if (decode_lua[0] == '\0') {
            new_decode = NULL;
            new_protos = NULL;
            new_proto_count = 0;
            new_decode_bytes = 0;
            new_proto_name[0] = '\0';
        } else {
            const size_t dlen = strlen(decode_lua);
            new_decode = compile_lua_script(decode_lua, dlen, "decode.lua",
                                            err_buf, err_len);
            if (new_decode == NULL) {
                close_lua_state(&new_origin);
                xSemaphoreGive(s_lua_lock);
                return ESP_ERR_INVALID_ARG;
            }
            lua_getglobal(new_decode, "get_air_paras");
            if (!lua_isfunction(new_decode, -1)) {
                close_lua_state(&new_decode);
                close_lua_state(&new_origin);
                set_err(err_buf, err_len, "decode.lua missing get_air_paras()");
                xSemaphoreGive(s_lua_lock);
                return ESP_ERR_INVALID_ARG;
            }
            lua_settop(new_decode, 0);

            if (!extract_ir_protocols(new_decode, &new_protos, &new_proto_count,
                                      new_proto_name, sizeof(new_proto_name),
                                      err_buf, err_len)) {
                close_lua_state(&new_decode);
                close_lua_state(&new_origin);
                xSemaphoreGive(s_lua_lock);
                return ESP_ERR_INVALID_ARG;
            }
            new_decode_bytes = dlen;
        }
    }

    if (replace_origin) {
        close_lua_state(&s_origin_L);
        s_origin_L = new_origin;
        s_origin_bytes = new_origin_bytes;
        strlcpy(s_info_json, new_info_json, sizeof(s_info_json));
    }
    if (replace_decode) {
        close_lua_state(&s_decode_L);
        free(s_decode_protocols);
        s_decode_L = new_decode;
        s_decode_protocols = new_protos;
        s_decode_protocol_count = new_proto_count;
        s_decode_bytes = new_decode_bytes;
        strlcpy(s_protocol_name, new_proto_name, sizeof(s_protocol_name));
    }

    xSemaphoreGive(s_lua_lock);
    ESP_LOGI(TAG, "Lua loaded: origin=%u B, decode=%u B (%u protos: %s)",
             (unsigned) s_origin_bytes, (unsigned) s_decode_bytes,
             (unsigned) s_decode_protocol_count, s_protocol_name);
    return ESP_OK;
}

void lua_ir_clear(void)
{
    if (s_lua_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lua_lock, pdMS_TO_TICKS(2000)) == pdTRUE) {
        close_lua_state(&s_origin_L);
        close_lua_state(&s_decode_L);
        free(s_decode_protocols);
        s_decode_protocols = NULL;
        s_decode_protocol_count = 0;
        s_origin_bytes = 0;
        s_decode_bytes = 0;
        s_info_json[0] = '\0';
        s_protocol_name[0] = '\0';
        xSemaphoreGive(s_lua_lock);
    }
}

void lua_ir_get_status(lua_ir_status_t *out_status)
{
    if (out_status == NULL) {
        return;
    }
    memset(out_status, 0, sizeof(*out_status));
    out_status->pool_ready = LuaPsramPoolInit();
    if (s_lua_lock != NULL && xSemaphoreTake(s_lua_lock, pdMS_TO_TICKS(1000)) == pdTRUE) {
        out_status->origin_loaded = (s_origin_L != NULL);
        out_status->decode_loaded = (s_decode_L != NULL && s_decode_protocols != NULL);
        out_status->origin_bytes = s_origin_bytes;
        out_status->decode_bytes = s_decode_bytes;
        out_status->protocol_count = s_decode_protocol_count;
        strlcpy(out_status->protocol_name, s_protocol_name,
                sizeof(out_status->protocol_name));
        strlcpy(out_status->info_json, s_info_json, sizeof(out_status->info_json));
        xSemaphoreGive(s_lua_lock);
    }
}

esp_err_t lua_ir_eval_tx(int state, int mode, int speed, int direct,
                         int temperature, int key, int freq_hz,
                         int32_t *out_durations, size_t max_durations,
                         size_t *out_count, uint32_t *out_freq_hz,
                         char *err_buf, size_t err_len)
{
    if (out_durations == NULL || out_count == NULL || out_freq_hz == NULL) {
        set_err(err_buf, err_len, "invalid output pointers");
        return ESP_ERR_INVALID_ARG;
    }
    if (s_lua_lock == NULL || xSemaphoreTake(s_lua_lock, pdMS_TO_TICKS(3000)) != pdTRUE) {
        set_err(err_buf, err_len, "lua busy");
        return ESP_ERR_TIMEOUT;
    }
    if (s_origin_L == NULL) {
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "origin.lua not loaded");
        return ESP_ERR_INVALID_STATE;
    }

    lua_State *L = s_origin_L;
    lua_settop(L, 0);
    lua_getglobal(L, "rmac_output");
    if (!lua_isfunction(L, -1)) {
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "rmac_output() not found");
        return ESP_ERR_INVALID_STATE;
    }

    lua_pushinteger(L, state);
    lua_pushinteger(L, mode);
    lua_pushinteger(L, speed);
    lua_pushinteger(L, direct);
    lua_pushinteger(L, temperature);
    lua_pushinteger(L, key);
    lua_pushinteger(L, freq_hz > 0 ? freq_hz : 38000);

    if (lua_pcall(L, 7, 1, 0) != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        set_err(err_buf, err_len, msg != NULL ? msg : "rmac_output failed");
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        return ESP_FAIL;
    }

    if (!lua_istable(L, -1)) {
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "rmac_output() did not return a table");
        return ESP_FAIL;
    }

    lua_rawgeti(L, -1, 1);
    lua_Integer raw_freq = lua_tointeger(L, -1);
    lua_pop(L, 1);

    lua_rawgeti(L, -1, 2);
    lua_Integer raw_len = lua_tointeger(L, -1);
    lua_pop(L, 1);

    if (raw_len <= 0 || (size_t) raw_len > max_durations) {
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "invalid pulse count from rmac_output");
        return ESP_ERR_INVALID_SIZE;
    }

    uint32_t norm_freq = 38000U;
    if (raw_freq > 0) {
        norm_freq = (raw_freq < 1000) ? (uint32_t) (raw_freq * 1000) : (uint32_t) raw_freq;
    }

    size_t valid_count = 0;
    for (lua_Integer i = 0; i < raw_len; ++i) {
        lua_rawgeti(L, -1, 3 + i);
        const lua_Integer v = lua_tointeger(L, -1);
        lua_pop(L, 1);
        if (v > 0) {
            out_durations[valid_count++] = (int32_t) v;
        }
    }

    lua_settop(L, 0);
    xSemaphoreGive(s_lua_lock);

    if (valid_count == 0) {
        set_err(err_buf, err_len, "rmac_output returned zero valid durations");
        return ESP_FAIL;
    }
    *out_freq_hz = norm_freq;
    *out_count = valid_count;
    return ESP_OK;
}

esp_err_t lua_ir_decode(const int32_t *durations, size_t count,
                        lua_ir_decode_result_t *out_res,
                        char *err_buf, size_t err_len)
{
    if (out_res == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_res, 0, sizeof(*out_res));
    out_res->state = -1;
    out_res->mode = -1;
    out_res->wind_speed = -1;
    out_res->wind_direct = -1;
    out_res->temperature = -1;

    if (durations == NULL || count == 0) {
        set_err(err_buf, err_len, "empty durations");
        return ESP_ERR_INVALID_ARG;
    }

    if (s_lua_lock == NULL || xSemaphoreTake(s_lua_lock, pdMS_TO_TICKS(2000)) != pdTRUE) {
        set_err(err_buf, err_len, "lua busy");
        return ESP_ERR_TIMEOUT;
    }
    if (s_decode_L == NULL || s_decode_protocols == NULL || s_decode_protocol_count == 0) {
        out_res->decode_loaded = false;
        xSemaphoreGive(s_lua_lock);
        return ESP_OK;
    }
    out_res->decode_loaded = true;

    const size_t use_count = (count > 4095U) ? 4095U : count;
    uint32_t *u_durs = (uint32_t *) heap_caps_malloc(
        use_count * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (u_durs == NULL) {
        u_durs = (uint32_t *) malloc(use_count * sizeof(uint32_t));
    }
    if (u_durs == NULL) {
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "out of memory");
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < use_count; ++i) {
        u_durs[i] = durations[i] > 0 ? (uint32_t) durations[i] : 1U;
    }

    IRData irdata;
    memset(&irdata, 0, sizeof(irdata));
    const BOOL matched = ir_parse_durations(
        &irdata, (uint32 *) u_durs, (uint32) use_count,
        s_decode_protocols, s_decode_protocol_count);
    free(u_durs);

    if (!matched || irdata.count == 0 || irdata.count > IRCOMPONENTSIZE) {
        xSemaphoreGive(s_lua_lock);
        return ESP_OK;
    }

    out_res->ir_matched = true;
    strlcpy(out_res->protocol_name, irdata.name, sizeof(out_res->protocol_name));
    out_res->irdata_count = irdata.count;
    for (uint32_t i = 0; i < irdata.count; ++i) {
        out_res->irdata[i] = irdata.data[i];
    }

    lua_State *L = s_decode_L;
    lua_settop(L, 0);
    lua_getglobal(L, "get_air_paras");
    if (!lua_isfunction(L, -1)) {
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        set_err(err_buf, err_len, "get_air_paras() not found");
        return ESP_FAIL;
    }

    for (uint32_t i = 0; i < irdata.count; ++i) {
        lua_pushinteger(L, (lua_Integer) irdata.data[i]);
    }
    if (lua_pcall(L, (int) irdata.count, 5, 0) != LUA_OK) {
        const char *msg = lua_tostring(L, -1);
        set_err(err_buf, err_len, msg != NULL ? msg : "get_air_paras failed");
        lua_settop(L, 0);
        xSemaphoreGive(s_lua_lock);
        return ESP_FAIL;
    }

    if (lua_gettop(L) == 5) {
        out_res->state = lua_isinteger(L, -5) ? (int) lua_tointeger(L, -5) : -1;
        out_res->mode = lua_isinteger(L, -4) ? (int) lua_tointeger(L, -4) : -1;
        out_res->wind_speed = lua_isinteger(L, -3) ? (int) lua_tointeger(L, -3) : -1;
        out_res->wind_direct = lua_isinteger(L, -2) ? (int) lua_tointeger(L, -2) : -1;
        out_res->temperature = lua_isinteger(L, -1) ? (int) lua_tointeger(L, -1) : -1;
        out_res->decoded_ok = (out_res->state == 0 || out_res->state == 1);
    }

    lua_settop(L, 0);
    xSemaphoreGive(s_lua_lock);
    return ESP_OK;
}
