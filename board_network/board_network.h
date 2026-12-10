#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOARD_NETWORK_EVENT_NONE = 0,
    BOARD_NETWORK_EVENT_STA_START,
    BOARD_NETWORK_EVENT_STA_CONNECTED,
    BOARD_NETWORK_EVENT_STA_DISCONNECTED,
    BOARD_NETWORK_EVENT_AP_START,
    BOARD_NETWORK_EVENT_GOT_IP,
    BOARD_NETWORK_EVENT_LOST_IP,
} board_network_event_t;

typedef struct {
    uint8_t ip[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
    uint8_t dns[4];
} board_network_info_t;

typedef void (*board_network_event_callback_t)(board_network_event_t event,
                                                void *context);

/** Register the board's Wi-Fi/IP observer. Safe to call more than once. */
esp_err_t board_network_init(board_network_event_callback_t callback, void *context);

bool board_network_is_connected(void);
uint32_t board_network_connected_tick(void);
board_network_event_t board_network_last_event(void);

bool board_network_get_ipv4_string(char *buffer, size_t buffer_size);
esp_err_t board_network_get_info(board_network_info_t *info);

/** Start SNTP time synchronization (global pool + Apple + AliCloud). */
void board_network_sntp_start(void);

#ifdef __cplusplus
}
#endif
