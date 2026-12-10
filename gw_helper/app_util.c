#include "app_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "board_kv.h"
#include "esp_system.h"
#include "nvs_flash.h"

bool g_print_log_enabled = true;

static int simp_toupper(int c)
{
    if (c >= 'a' && c <= 'z') {
        c = c - ('a' - 'A');
    }
    return c;
}

unsigned int hex2bin(const char *ibuf, unsigned char *obuf, unsigned int max_olen)
{
    unsigned int j = 0;
    unsigned int by = 0;
    const unsigned int len = (unsigned int) strlen(ibuf);
    for (unsigned int i = 0; i < len; i++) {
        if (i == (2U * max_olen)) {
            return j + 1U;
        }
        const unsigned char ch = (unsigned char) simp_toupper((unsigned char) *ibuf++);
        if (ch >= '0' && ch <= '9') {
            by = (by << 4) + ch - '0';
        } else if (ch >= 'A' && ch <= 'F') {
            by = (by << 4) + ch - 'A' + 10;
        } else {
            return 0;
        }
        if (i & 1U) {
            j = ((i + 1U) / 2U) - 1U;
            obuf[j] = (unsigned char) (by & 0xffU);
        }
    }
    return j + 1U;
}

int bin2hex(const unsigned char *src, char *dest, unsigned int src_len, unsigned int dest_len)
{
    if (!src || !dest || dest_len < src_len * 2U + 1U) {
        return 0;
    }
    for (unsigned int i = 0; i < src_len; i++, src++) {
        uint8_t ch = (*src >> 4) & 0x0F;
        dest[i << 1] = (char) (ch + ((ch < 10) ? 48 : 87));
        ch = *src & 0x0F;
        dest[(i << 1) + 1] = (char) (ch + ((ch < 10) ? 48 : 87));
    }
    dest[2U * src_len] = '\0';
    return (int) (src_len * 2U + 1U);
}

void print_arr(const unsigned char *rk, int len)
{
    if (!g_print_log_enabled || rk == NULL) {
        return;
    }
    for (int i = 0; i < len; ++i) {
        printf("%02x ", rk[i]);
    }
    printf("\n");
}

unsigned int utc_timestamp(void)
{
    time_t now = 0;
    time(&now);
    return (unsigned int) now;
}

void app_util_endian_change(void *dst, const void *src, int len)
{
    if (len <= 0 || dst == NULL || src == NULL) {
        return;
    }
    for (int i = 0; i < len; i++) {
        ((uint8_t *) dst)[len - 1 - i] = ((const uint8_t *) src)[i];
    }
}

char *app_util_mac_addr_str(const void *addr)
{
    static char addr_str[13];
    bin2hex((const unsigned char *) addr, addr_str, 6, sizeof(addr_str));
    return addr_str;
}

void app_util_reset_dev(void)
{
    (void) nvs_flash_erase();
    (void) board_kv_erase();
    esp_restart();
}
