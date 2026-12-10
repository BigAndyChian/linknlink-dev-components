#include "url_ota.h"

#include <stdlib.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "url_ota";

#define URL_OTA_MAX_URL_LENGTH 512U
#define URL_OTA_MAX_ATTEMPTS 3U
#define URL_OTA_RETRY_DELAY_MS 5000U
#define URL_OTA_TASK_STACK_SIZE 8192U

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_initialized;
static bool s_in_progress;
static url_ota_event_callback_t s_callback;
static void *s_callback_context;
static int s_total_size = -1;
static int s_expected_size = -1;
static int s_last_percent;
static int s_last_logged_bytes;

static void notify(url_ota_event_t event, int written, int total, esp_err_t error)
{
    url_ota_event_callback_t callback;
    void *context;
    taskENTER_CRITICAL(&s_lock);
    callback = s_callback;
    context = s_callback_context;
    taskEXIT_CRITICAL(&s_lock);
    if (callback != NULL) {
        callback(event, written, total, error, context);
    }
}

static void https_ota_event_handler(void *arg, esp_event_base_t event_base,
                                    int32_t event_id, void *event_data)
{
    (void) arg;
    if (event_base != ESP_HTTPS_OTA_EVENT ||
        event_id < ESP_HTTPS_OTA_START || event_id > ESP_HTTPS_OTA_ABORT) {
        return;
    }

    const esp_https_ota_event_t event = (esp_https_ota_event_t) event_id;
    int written = -1;
    int total = -1;
    esp_err_t error = ESP_OK;
    switch (event) {
    case ESP_HTTPS_OTA_START:
        taskENTER_CRITICAL(&s_lock);
        s_last_percent = 0;
        s_last_logged_bytes = 0;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "OTA started");
        break;
    case ESP_HTTPS_OTA_CONNECTED:
        ESP_LOGI(TAG, "connected to server");
        break;
    case ESP_HTTPS_OTA_GET_IMG_DESC:
        ESP_LOGI(TAG, "reading image description");
        break;
    case ESP_HTTPS_OTA_VERIFY_CHIP_ID:
        if (event_data != NULL) {
            ESP_LOGI(TAG, "verifying chip id: %d", *(esp_chip_id_t *) event_data);
        }
        break;
    case ESP_HTTPS_OTA_VERIFY_CHIP_REVISION:
        if (event_data != NULL) {
            ESP_LOGI(TAG, "verifying chip revision: %u", *(uint16_t *) event_data);
        }
        break;
    case ESP_HTTPS_OTA_DECRYPT_CB:
        ESP_LOGI(TAG, "decrypt callback");
        break;
    case ESP_HTTPS_OTA_WRITE_FLASH:
        if (event_data != NULL) {
            written = *(int *) event_data;
        }
        taskENTER_CRITICAL(&s_lock);
        total = s_total_size;
        taskEXIT_CRITICAL(&s_lock);
        if (written >= 0 && total > 0) {
            int percent = written * 100 / total;
            if (percent > 100) {
                percent = 100;
            }
            taskENTER_CRITICAL(&s_lock);
            const bool report = percent > s_last_percent;
            if (report) {
                s_last_percent = percent;
            }
            taskEXIT_CRITICAL(&s_lock);
            if (report) {
                ESP_LOGI(TAG, "%d / %d (%d%%)", written, total, percent);
            }
        } else if (written > 0) {
            taskENTER_CRITICAL(&s_lock);
            const bool report = (written - s_last_logged_bytes) >= (256 * 1024);
            if (report) {
                s_last_logged_bytes = written;
            }
            taskEXIT_CRITICAL(&s_lock);
            if (report) {
                ESP_LOGI(TAG, "%d bytes written (total unknown)", written);
            }
        }
        break;
    case ESP_HTTPS_OTA_UPDATE_BOOT_PARTITION:
        if (event_data != NULL) {
            ESP_LOGI(TAG, "boot partition updated, subtype: %d",
                     *(esp_partition_subtype_t *) event_data);
        }
        break;
    case ESP_HTTPS_OTA_FINISH:
        ESP_LOGI(TAG, "OTA finish");
        break;
    case ESP_HTTPS_OTA_ABORT:
        ESP_LOGI(TAG, "OTA abort");
        break;
    }
    static const url_ota_event_t event_map[] = {
        URL_OTA_EVENT_START,
        URL_OTA_EVENT_CONNECTED,
        URL_OTA_EVENT_GET_IMAGE_DESC,
        URL_OTA_EVENT_VERIFY_CHIP_ID,
        URL_OTA_EVENT_VERIFY_CHIP_REVISION,
        URL_OTA_EVENT_DECRYPT,
        URL_OTA_EVENT_WRITE_FLASH,
        URL_OTA_EVENT_UPDATE_BOOT_PARTITION,
        URL_OTA_EVENT_FINISH,
        URL_OTA_EVENT_ABORT,
    };
    notify(event_map[event], written, total, error);
}

esp_err_t url_ota_init(url_ota_event_callback_t callback, void *context)
{
    taskENTER_CRITICAL(&s_lock);
    s_callback = callback;
    s_callback_context = context;
    const bool initialized = s_initialized;
    taskEXIT_CRITICAL(&s_lock);
    if (initialized) {
        return ESP_OK;
    }

    const esp_err_t err = esp_event_handler_register(ESP_HTTPS_OTA_EVENT,
                                                      ESP_EVENT_ANY_ID,
                                                      https_ota_event_handler,
                                                      NULL);
    if (err != ESP_OK) {
        return err;
    }
    taskENTER_CRITICAL(&s_lock);
    s_initialized = true;
    taskEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

static bool valid_url(const char *url, size_t *length)
{
    if (url == NULL) {
        return false;
    }
    const size_t len = strnlen(url, URL_OTA_MAX_URL_LENGTH);
    if (length != NULL) {
        *length = len;
    }
    return len > 0U && len < URL_OTA_MAX_URL_LENGTH &&
           (strncmp(url, "http://", 7U) == 0 ||
            strncmp(url, "https://", 8U) == 0);
}

static void ota_task(void *parameter)
{
    char *url = parameter;
    esp_err_t final_error = ESP_FAIL;
    for (unsigned int attempt = 0; attempt < URL_OTA_MAX_ATTEMPTS; ++attempt) {
        esp_http_client_config_t http_config = {
            .url = url,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .buffer_size = 2048,
            .buffer_size_tx = 2048,
            .keep_alive_enable = true,
        };
        esp_https_ota_config_t ota_config = {
            .http_config = &http_config,
        };

        ESP_LOGI(TAG, "attempting (%u/%u) to download update from %s",
                 attempt + 1U, URL_OTA_MAX_ATTEMPTS, url);
        taskENTER_CRITICAL(&s_lock);
        s_total_size = -1;
        taskEXIT_CRITICAL(&s_lock);
        esp_https_ota_handle_t handle = NULL;
        final_error = esp_https_ota_begin(&ota_config, &handle);
        if (final_error == ESP_OK && handle == NULL) {
            final_error = ESP_FAIL;
        } else if (final_error == ESP_OK) {
            int total_size = esp_https_ota_get_image_size(handle);
            taskENTER_CRITICAL(&s_lock);
            if (total_size <= 0 && s_expected_size > 0) {
                total_size = s_expected_size;
            }
            s_total_size = total_size;
            taskEXIT_CRITICAL(&s_lock);
            do {
                final_error = esp_https_ota_perform(handle);
            } while (final_error == ESP_ERR_HTTPS_OTA_IN_PROGRESS);

            if (final_error == ESP_OK) {
                final_error = esp_https_ota_finish(handle);
            } else {
                (void) esp_https_ota_abort(handle);
            }
            /* OTA events are posted to the default event loop asynchronously.
             * Keep the size available until the next transaction so queued
             * WRITE_FLASH events can still report a meaningful percentage. */
        }

        if (final_error == ESP_OK) {
            notify(URL_OTA_EVENT_SUCCESS, -1, -1, ESP_OK);
            ESP_LOGI(TAG, "OTA succeeded, rebooting in 1s");
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
            break;
        }
        ESP_LOGE(TAG, "firmware upgrade failed on attempt %u: %s",
                 attempt + 1U, esp_err_to_name(final_error));
        if (attempt + 1U < URL_OTA_MAX_ATTEMPTS) {
            vTaskDelay(pdMS_TO_TICKS(URL_OTA_RETRY_DELAY_MS));
        }
    }

    if (final_error != ESP_OK) {
        notify(URL_OTA_EVENT_FAILED, -1, -1, final_error);
    }
    taskENTER_CRITICAL(&s_lock);
    s_in_progress = false;
    taskEXIT_CRITICAL(&s_lock);
    free(url);
    vTaskDelete(NULL);
}

esp_err_t url_ota_start_with_size(const char *url, int expected_size)
{
    size_t length = 0U;
    if (!valid_url(url, &length)) {
        return (url == NULL || length == 0U) ? ESP_ERR_INVALID_ARG :
               (length >= URL_OTA_MAX_URL_LENGTH ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_ARG);
    }
#if !CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP
    if (strncmp(url, "http://", 7U) == 0) {
        ESP_LOGE(TAG, "plain HTTP OTA is disabled by SDK configuration");
        return ESP_ERR_NOT_SUPPORTED;
    }
#endif
    taskENTER_CRITICAL(&s_lock);
    const bool initialized = s_initialized;
    taskEXIT_CRITICAL(&s_lock);
    if (!initialized) {
        const esp_err_t err = url_ota_init(NULL, NULL);
        if (err != ESP_OK) {
            return err;
        }
    }

    taskENTER_CRITICAL(&s_lock);
    if (s_in_progress) {
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_in_progress = true;
    s_expected_size = expected_size;
    taskEXIT_CRITICAL(&s_lock);

    char *url_copy = malloc(length + 1U);
    if (url_copy == NULL) {
        taskENTER_CRITICAL(&s_lock);
        s_in_progress = false;
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_NO_MEM;
    }
    memcpy(url_copy, url, length + 1U);
    if (xTaskCreate(ota_task, "url_ota_task", URL_OTA_TASK_STACK_SIZE,
                    url_copy, 5, NULL) != pdPASS) {
        free(url_copy);
        taskENTER_CRITICAL(&s_lock);
        s_in_progress = false;
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t url_ota_start(const char *url)
{
    return url_ota_start_with_size(url, -1);
}

bool url_ota_is_in_progress(void)
{
    taskENTER_CRITICAL(&s_lock);
    const bool in_progress = s_in_progress;
    taskEXIT_CRITICAL(&s_lock);
    return in_progress;
}
