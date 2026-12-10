#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMOTION_ULTRA_VERSION_NUM   100
#define EMOTION_ULTRA_DEVTYPE       44247
#define EMOTION_ULTRA_VERSION       "V44247_100"
#define GW_DEVTYPE                  EMOTION_ULTRA_DEVTYPE
#define GW_VERSION_NUM              EMOTION_ULTRA_VERSION_NUM
#define GW_VERSION                  EMOTION_ULTRA_VERSION

extern uint8_t g_mac_addr[];
extern bool g_esphome_init_done;

#define DNA_HARDWARE_PLATFORM_NAME  "esp32s3n16r2"

void board_init(void);

#ifdef __cplusplus
}
#endif
