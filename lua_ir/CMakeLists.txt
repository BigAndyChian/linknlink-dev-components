file(GLOB LUA_SRCS "${CMAKE_CURRENT_LIST_DIR}/lua/*.c")

idf_component_register(
    SRCS "lua_ir.c" "lua_psram_pool.c" "ir_parse/src/ir.c" ${LUA_SRCS}
    INCLUDE_DIRS "." "lua" "ir_parse/inc"
    REQUIRES esp_psram freertos heap log
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=format-truncation
    -Wno-error=implicit-fallthrough
)
