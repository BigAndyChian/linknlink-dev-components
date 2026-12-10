#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Events emitted while a URL OTA transaction is running. */
typedef enum {
    URL_OTA_EVENT_START = 0,
    URL_OTA_EVENT_CONNECTED,
    URL_OTA_EVENT_GET_IMAGE_DESC,
    URL_OTA_EVENT_VERIFY_CHIP_ID,
    URL_OTA_EVENT_VERIFY_CHIP_REVISION,
    URL_OTA_EVENT_DECRYPT,
    URL_OTA_EVENT_WRITE_FLASH,
    URL_OTA_EVENT_UPDATE_BOOT_PARTITION,
    URL_OTA_EVENT_FINISH,
    URL_OTA_EVENT_ABORT,
    URL_OTA_EVENT_SUCCESS,
    URL_OTA_EVENT_FAILED,
} url_ota_event_t;

/**
 * OTA progress/status callback.
 *
 * For URL_OTA_EVENT_WRITE_FLASH, written and total contain the number of
 * bytes written and the image size.  They are -1 when unavailable.  For
 * URL_OTA_EVENT_FAILED, error contains the final esp_err_t value.
 */
typedef void (*url_ota_event_callback_t)(url_ota_event_t event,
                                         int written,
                                         int total,
                                         esp_err_t error,
                                         void *context);

/** Register an optional observer. Calling this more than once is safe. */
esp_err_t url_ota_init(url_ota_event_callback_t callback, void *context);

/**
 * Start an asynchronous HTTP/HTTPS URL OTA transaction.
 * Plain HTTP additionally requires CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP; HTTPS is
 * the secure default and uses the ESP-IDF certificate bundle.
 */
esp_err_t url_ota_start(const char *url);

/**
 * Start an asynchronous HTTP/HTTPS URL OTA transaction with an optional
 * fallback image size (bytes) used when the server omits Content-Length.
 * Pass expected_size <= 0 to rely solely on Content-Length.
 */
esp_err_t url_ota_start_with_size(const char *url, int expected_size);

/** Return true while the OTA task is active (including retry delays). */
bool url_ota_is_in_progress(void);

#ifdef __cplusplus
}
#endif
