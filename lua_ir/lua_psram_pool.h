#ifndef LUA_PSRAM_POOL_H
#define LUA_PSRAM_POOL_H

#include <stdbool.h>
#include <stddef.h>

bool LuaPsramPoolInit(void);
void *LuaPsramPoolAlloc(void *ptr, size_t nsize);

#endif
