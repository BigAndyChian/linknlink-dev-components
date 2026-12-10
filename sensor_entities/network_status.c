#include "network_status.h"

#include "board_led.h"
#include "board_network.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PROV_BLINK_CYCLE_MS 3200U

static bool s_has_connected_once = false;
static bool s_rebooting = false;
static bool s_prov_blink_active = false;
static TickType_t s_prov_blink_start_tick = 0;

void network_status_on_factory_reset(void)
{
    s_has_connected_once = false;
    s_rebooting = true;
    s_prov_blink_active = false;
}

static bool has_saved_wifi_credentials(void)
{
    wifi_config_t conf = {0};
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) == ESP_OK) {
        if (conf.sta.ssid[0] != '\0') {
            return true;
        }
    }
    return false;
}

static void prov_led_update(void)
{
    const TickType_t now = xTaskGetTickCount();

    (void) LED_set(LED_RED, LED_OFF, 0, 0, 0, false);
    (void) LED_set(LED_GREEN, LED_OFF, 0, 0, 0, false);

    if (!s_prov_blink_active ||
        (now - s_prov_blink_start_tick) >= pdMS_TO_TICKS(PROV_BLINK_CYCLE_MS)) {
        s_prov_blink_active = true;
        s_prov_blink_start_tick = now;
        (void) LED_set(LED_BLUE, LED_OFF, 0, 0, 0, false);
        (void) LED_set(LED_BLUE, LED_BLINK, 200, 200, 4, false);
    }
}

void network_status_led_update(void)
{
    if (s_rebooting) {
        return;
    }

    if (board_network_is_connected()) {
        s_has_connected_once = true;
        s_prov_blink_active = false;
        (void) LED_set(LED_RED, LED_OFF, 0, 0, 0, false);
        (void) LED_set(LED_GREEN, LED_OFF, 0, 0, 0, false);
        (void) LED_set(LED_BLUE, LED_OFF, 0, 0, 0, false);
        return;
    }

    if (s_has_connected_once || has_saved_wifi_credentials()) {
        s_prov_blink_active = false;
        (void) LED_set(LED_RED, LED_OFF, 0, 0, 0, false);
        (void) LED_set(LED_GREEN, LED_OFF, 0, 0, 0, false);
        (void) LED_set(LED_BLUE, LED_BLINK, 1000, 1000, 0, false);
        return;
    }

    /* Unprovisioned (Captive Portal / Serial Improv): blue fast burst blink */
    prov_led_update();
}
