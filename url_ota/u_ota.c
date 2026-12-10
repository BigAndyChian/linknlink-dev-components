#include "u_ota.h"

#include "board_led.h"
#include "esp_log.h"
#include "url_ota.h"

static const char *TAG = "u_ota";

static void ota_event_callback(url_ota_event_t event, int written, int total,
                               esp_err_t error, void *context)
{
    (void) written;
    (void) total;
    (void) context;
    if (event == URL_OTA_EVENT_WRITE_FLASH) {
        (void) LED_set(LED_GREEN, LED_BLINK, 200, 200, 1, false);
        (void) LED_set(LED_BLUE, LED_BLINK, 200, 200, 1, false);
        (void) LED_set(LED_RED, LED_BLINK, 200, 200, 1, false);
    } else if (event == URL_OTA_EVENT_FAILED) {
        ESP_LOGE(TAG, "firmware upgrade failed: %s", esp_err_to_name(error));
    }
}

void ThreadOtaProcessStart(const char *para)
{
    esp_err_t err = url_ota_init(ota_event_callback, NULL);
    if (err == ESP_OK) {
        err = url_ota_start(para);
    }
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "firmware upgrade already in progress");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "firmware upgrade was not started: %s",
                 esp_err_to_name(err));
    }
}

bool OtaInProgress(void)
{
    return url_ota_is_in_progress();
}
