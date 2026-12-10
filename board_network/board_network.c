#include "board_network.h"

#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board_network";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_initialized;
static bool s_connected;
static uint32_t s_connected_tick;
static board_network_event_t s_last_event;
static board_network_event_callback_t s_callback;
static void *s_callback_context;

/* connected < 0 preserves the current IP state. */
static void update_state(board_network_event_t event, int connected)
{
    board_network_event_callback_t callback;
    void *context;
    taskENTER_CRITICAL(&s_lock);
    s_last_event = event;
    if (connected >= 0) {
        s_connected = connected != 0;
    }
    if (event == BOARD_NETWORK_EVENT_GOT_IP) {
        s_connected_tick = (uint32_t) xTaskGetTickCount() | 1U;
    }
    callback = s_callback;
    context = s_callback_context;
    taskEXIT_CRITICAL(&s_lock);
    if (callback != NULL) {
        callback(event, context);
    }
}

static void sntp_sync_notification_cb(struct timeval *tv)
{
    if (tv == NULL) {
        return;
    }
    time_t now = tv->tv_sec;
    struct tm timeinfo;
    gmtime_r(&now, &timeinfo);
    char strftime_buf[64];
    strftime(strftime_buf, sizeof(strftime_buf), "%Y-%m-%d %H:%M:%S UTC", &timeinfo);
    ESP_LOGI(TAG, "SNTP time synchronized: %s", strftime_buf);
}

void board_network_sntp_start(void)
{
    if (esp_sntp_enabled()) {
        return;
    }
    ESP_LOGI(TAG, "Starting SNTP time synchronization (pool.ntp.org, time.apple.com, ntp.aliyun.com)");
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
#if defined(LWIP_DHCP_GET_NTP_SRV) && LWIP_DHCP_GET_NTP_SRV
    esp_sntp_servermode_dhcp(true);
#endif
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.apple.com");
    esp_sntp_setservername(2, "ntp.aliyun.com");
    esp_sntp_set_time_sync_notification_cb(sntp_sync_notification_cb);
    esp_sntp_init();
}

static void event_handler(void *arg, esp_event_base_t event_base,
                          int32_t event_id, void *event_data)
{
    (void) arg;
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
        case WIFI_EVENT_STA_START:
            update_state(BOARD_NETWORK_EVENT_STA_START, 0);
            break;
        case WIFI_EVENT_STA_CONNECTED:
            update_state(BOARD_NETWORK_EVENT_STA_CONNECTED, -1);
            break;
        case WIFI_EVENT_STA_DISCONNECTED:
            update_state(BOARD_NETWORK_EVENT_STA_DISCONNECTED, 0);
            break;
        case WIFI_EVENT_AP_START:
            update_state(BOARD_NETWORK_EVENT_AP_START, -1);
            break;
        default:
            break;
        }
    } else if (event_base == IP_EVENT) {
        if (event_id == IP_EVENT_STA_GOT_IP) {
            const ip_event_got_ip_t *event = event_data;
            if (event != NULL) {
                ESP_LOGI(TAG, "station address " IPSTR, IP2STR(&event->ip_info.ip));
            }
            update_state(BOARD_NETWORK_EVENT_GOT_IP, 1);
            board_network_sntp_start();
        } else if (event_id == IP_EVENT_STA_LOST_IP) {
            ESP_LOGW(TAG, "station lost its IP address");
            update_state(BOARD_NETWORK_EVENT_LOST_IP, 0);
        }
    }
}

esp_err_t board_network_init(board_network_event_callback_t callback, void *context)
{
    taskENTER_CRITICAL(&s_lock);
    s_callback = callback;
    s_callback_context = context;
    const bool initialized = s_initialized;
    taskEXIT_CRITICAL(&s_lock);
    if (initialized) {
        return ESP_OK;
    }

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_netif_init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_event_loop_create_default failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                     event_handler, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register WIFI_EVENT failed: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID,
                                     event_handler, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register IP_EVENT failed: %s", esp_err_to_name(err));
        (void) esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            event_handler);
        return err;
    }
    taskENTER_CRITICAL(&s_lock);
    s_initialized = true;
    taskEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

bool board_network_is_connected(void)
{
    taskENTER_CRITICAL(&s_lock);
    const bool connected = s_connected;
    taskEXIT_CRITICAL(&s_lock);
    return connected;
}

uint32_t board_network_connected_tick(void)
{
    taskENTER_CRITICAL(&s_lock);
    const uint32_t tick = s_connected_tick;
    taskEXIT_CRITICAL(&s_lock);
    return tick;
}

board_network_event_t board_network_last_event(void)
{
    taskENTER_CRITICAL(&s_lock);
    const board_network_event_t event = s_last_event;
    taskEXIT_CRITICAL(&s_lock);
    return event;
}

bool board_network_get_ipv4_string(char *buffer, size_t buffer_size)
{
    if (buffer == NULL || buffer_size == 0U) {
        return false;
    }
    esp_netif_t *netif = esp_netif_get_default_netif();
    esp_netif_ip_info_t ip_info;
    if (netif == NULL || esp_netif_get_ip_info(netif, &ip_info) != ESP_OK) {
        buffer[0] = '\0';
        return false;
    }
    return esp_ip4addr_ntoa(&ip_info.ip, buffer, buffer_size) != NULL;
}

esp_err_t board_network_get_info(board_network_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(info, 0, sizeof(*info));
    esp_netif_t *netif = esp_netif_get_default_netif();
    if (netif == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_netif_ip_info_t ip_info;
    esp_err_t err = esp_netif_get_ip_info(netif, &ip_info);
    if (err != ESP_OK) {
        return err;
    }
    memcpy(info->ip, &ip_info.ip, sizeof(info->ip));
    memcpy(info->netmask, &ip_info.netmask, sizeof(info->netmask));
    memcpy(info->gateway, &ip_info.gw, sizeof(info->gateway));

    esp_netif_dns_info_t dns_info = {0};
    if (esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns_info) == ESP_OK &&
        dns_info.ip.type == ESP_IPADDR_TYPE_V4) {
        memcpy(info->dns, &dns_info.ip.u_addr.ip4, sizeof(info->dns));
    }
    return ESP_OK;
}
