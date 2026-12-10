#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern bool g_print_log_enabled;

unsigned int hex2bin(const char *ibuf, unsigned char *obuf, unsigned int max_olen);
int bin2hex(const unsigned char *src, char *dest, unsigned int src_len, unsigned int dest_len);
void print_arr(const unsigned char *rk, int len);
unsigned int utc_timestamp(void);
void app_util_endian_change(void *dst, const void *src, int len);
char *app_util_mac_addr_str(const void *addr);
void app_util_reset_dev(void);

#ifdef __cplusplus
}
#endif
