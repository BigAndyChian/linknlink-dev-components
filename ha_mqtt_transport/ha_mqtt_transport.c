#include "ha_mqtt_transport.h"

#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "mqtt_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define HA_MQTT_TRANSPORT_URI_MAX       192U
#define HA_MQTT_TRANSPORT_USERNAME_MAX   65U
#define HA_MQTT_TRANSPORT_PASSWORD_MAX   65U
#define HA_MQTT_TRANSPORT_CLIENT_ID_MAX  65U
#define HA_MQTT_TRANSPORT_TOPIC_MAX     192U
#define HA_MQTT_TRANSPORT_LWT_MSG_MAX    32U
#define HA_MQTT_TRANSPORT_PAYLOAD_MAX  4096U
#define HA_MQTT_TRANSPORT_CA_MAX       4096U

static const char *TAG = "ha_mqtt_transport";
static esp_mqtt_client_handle_t s_client;
static SemaphoreHandle_t s_lock;
static bool s_connected;
static int s_active_ops;
static ha_mqtt_transport_connection_callback_t s_connection_callback;
static ha_mqtt_transport_message_callback_t s_message_callback;
static void *s_callback_context;
static char s_uri[HA_MQTT_TRANSPORT_URI_MAX];
static char s_username[HA_MQTT_TRANSPORT_USERNAME_MAX];
static char s_password[HA_MQTT_TRANSPORT_PASSWORD_MAX];
static char s_client_id[HA_MQTT_TRANSPORT_CLIENT_ID_MAX];
static char s_lwt_topic[HA_MQTT_TRANSPORT_TOPIC_MAX];
static char s_lwt_message[HA_MQTT_TRANSPORT_LWT_MSG_MAX];
static char s_rx_topic[HA_MQTT_TRANSPORT_TOPIC_MAX];
/* 4 KB reassembly buffer, written from the esp-mqtt event task (never an ISR),
 * so it can live in PSRAM and leave internal RAM for driver DMA. */
static char *s_rx_payload;
/* Snapshot handed to the callback after the lock is released, so it must not
 * alias s_rx_payload. Same PSRAM rationale. */
static char *s_cb_payload;
static char *s_ca_cert;
static size_t s_rx_expected;
static size_t s_rx_received;
static size_t s_rx_total;
static bool s_rx_active;

static void lock_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
}

static bool rx_buffers_init(void)
{
    if (s_rx_payload == NULL) {
        s_rx_payload = heap_caps_malloc(HA_MQTT_TRANSPORT_PAYLOAD_MAX, MALLOC_CAP_SPIRAM);
    }
    if (s_cb_payload == NULL) {
        s_cb_payload = heap_caps_malloc(HA_MQTT_TRANSPORT_PAYLOAD_MAX, MALLOC_CAP_SPIRAM);
    }
    if (s_ca_cert == NULL) {
        s_ca_cert = heap_caps_malloc(HA_MQTT_TRANSPORT_CA_MAX, MALLOC_CAP_SPIRAM);
    }
    return s_rx_payload != NULL && s_cb_payload != NULL && s_ca_cert != NULL;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    (void) handler_args;
    (void) base;
    esp_mqtt_event_handle_t event = event_data;
    if (event == NULL || s_rx_payload == NULL || s_cb_payload == NULL) {
        return;
    }

    ha_mqtt_transport_connection_callback_t connection_callback = NULL;
    ha_mqtt_transport_message_callback_t message_callback = NULL;
    void *context = NULL;
    char topic[HA_MQTT_TRANSPORT_TOPIC_MAX];
    char *payload = s_cb_payload;
    bool notify_connection = false;
    bool connected = false;
    bool notify_message = false;

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    switch ((esp_mqtt_event_id_t) event_id) {
    case MQTT_EVENT_CONNECTED:
        s_connected = true;
        connection_callback = s_connection_callback;
        context = s_callback_context;
        notify_connection = true;
        connected = true;
        break;
    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        s_rx_active = false;
        s_rx_expected = 0U;
        s_rx_received = 0U;
        s_rx_total = 0U;
        connection_callback = s_connection_callback;
        context = s_callback_context;
        notify_connection = true;
        connected = false;
        break;
    case MQTT_EVENT_DATA: {
        const size_t topic_len = event->topic_len < HA_MQTT_TRANSPORT_TOPIC_MAX - 1U
                                     ? (size_t) event->topic_len
                                     : HA_MQTT_TRANSPORT_TOPIC_MAX - 1U;
        const size_t total_len = event->total_data_len > 0
                                     ? (size_t) event->total_data_len
                                     : (size_t) event->data_len;
        if (event->current_data_offset == 0U) {
            if (event->topic != NULL && topic_len > 0U) {
                memcpy(s_rx_topic, event->topic, topic_len);
            }
            s_rx_topic[topic_len] = '\0';
            s_rx_total = total_len;
            s_rx_expected = total_len < HA_MQTT_TRANSPORT_PAYLOAD_MAX - 1U
                                ? total_len
                                : HA_MQTT_TRANSPORT_PAYLOAD_MAX - 1U;
            s_rx_received = 0U;
            s_rx_active = true;
        }
        if (s_rx_active && event->data != NULL &&
            event->current_data_offset < s_rx_expected) {
            size_t copy_len = (size_t) event->data_len;
            if (copy_len > s_rx_expected - (size_t) event->current_data_offset) {
                copy_len = s_rx_expected - (size_t) event->current_data_offset;
            }
            memcpy(s_rx_payload + event->current_data_offset, event->data, copy_len);
            const size_t end = (size_t) event->current_data_offset + copy_len;
            if (end > s_rx_received) {
                s_rx_received = end;
            }
        }
        if (s_rx_active &&
            (size_t) event->current_data_offset + (size_t) event->data_len >= s_rx_total) {
            s_rx_payload[s_rx_received < HA_MQTT_TRANSPORT_PAYLOAD_MAX
                             ? s_rx_received
                             : HA_MQTT_TRANSPORT_PAYLOAD_MAX - 1U] = '\0';
            memcpy(topic, s_rx_topic, sizeof(topic));
            memcpy(payload, s_rx_payload, HA_MQTT_TRANSPORT_PAYLOAD_MAX);
            message_callback = s_message_callback;
            context = s_callback_context;
            notify_message = true;
            if (s_rx_total > s_rx_expected) {
                ESP_LOGW(TAG, "truncated MQTT payload from %u to %u bytes",
                         (unsigned) s_rx_total, (unsigned) s_rx_expected);
            }
            s_rx_active = false;
            s_rx_expected = 0U;
            s_rx_received = 0U;
            s_rx_total = 0U;
        }
        break;
    }
    case MQTT_EVENT_ERROR:
        if (event->error_handle != NULL) {
            ESP_LOGW(TAG, "MQTT error type=%d", event->error_handle->error_type);
        }
        break;
    default:
        break;
    }
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }

    if (notify_connection && connection_callback != NULL) {
        connection_callback(connected, context);
    }
    if (notify_message && message_callback != NULL) {
        message_callback(topic, payload, context);
    }
}

esp_err_t ha_mqtt_transport_start(const ha_mqtt_transport_config_t *config)
{
    if (config == NULL || config->uri == NULL || config->uri[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    lock_init();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (!rx_buffers_init()) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_client != NULL) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    strlcpy(s_uri, config->uri, sizeof(s_uri));
    strlcpy(s_username, config->username != NULL ? config->username : "", sizeof(s_username));
    strlcpy(s_password, config->password != NULL ? config->password : "", sizeof(s_password));
    strlcpy(s_client_id, config->client_id != NULL ? config->client_id : "", sizeof(s_client_id));
    strlcpy(s_lwt_topic, config->lwt_topic != NULL ? config->lwt_topic : "", sizeof(s_lwt_topic));
    strlcpy(s_lwt_message, config->lwt_message != NULL ? config->lwt_message : "", sizeof(s_lwt_message));
    s_connection_callback = config->connection_callback;
    s_message_callback = config->message_callback;
    s_callback_context = config->callback_context;
    s_connected = false;
    s_rx_active = false;
    s_rx_expected = 0U;
    s_rx_received = 0U;
    s_rx_total = 0U;

    const char *ca_cert_ptr = NULL;
    size_t ca_cert_len = 0U;
    if (config->use_tls && config->ca_cert != NULL && config->ca_cert[0] != '\0') {
        strlcpy(s_ca_cert, config->ca_cert, HA_MQTT_TRANSPORT_CA_MAX);
        ca_cert_ptr = s_ca_cert;
        ca_cert_len = strlen(s_ca_cert) + 1U;
    }

    /* The last will is the only availability signal that survives a power cut:
     * a graceful shutdown can publish "offline" itself, a crash cannot. */
    const bool has_lwt = s_lwt_topic[0] != '\0';
    const esp_mqtt_client_config_t mqtt_config = {
        .broker = {
            .address.uri = s_uri,
            .verification = {
                .crt_bundle_attach = (config->use_tls && config->use_crt_bundle) ? esp_crt_bundle_attach : NULL,
                .certificate = ca_cert_ptr,
                .certificate_len = ca_cert_len,
                .skip_cert_common_name_check = config->skip_cert_cn_check,
            },
        },
        .credentials = {
            .username = s_username,
            .client_id = s_client_id,
            .authentication.password = s_password,
        },
        .session = {
            .last_will = {
                .topic = has_lwt ? s_lwt_topic : NULL,
                .msg = has_lwt ? s_lwt_message : NULL,
                .msg_len = has_lwt ? (int) strlen(s_lwt_message) : 0,
                .qos = has_lwt ? config->lwt_qos : 0,
                .retain = (has_lwt && config->lwt_retain) ? 1 : 0,
            },
            .keepalive = 60,
        },
        .network = {
            .reconnect_timeout_ms = 5000,
            .timeout_ms = 10000,
            .tcp_keep_alive_cfg = {
                .keep_alive_enable = true,
                .keep_alive_idle = 30,
                .keep_alive_interval = 5,
                .keep_alive_count = 5,
            },
        },
        .buffer = {
            .size = 2048,
            .out_size = 2048,
        },
    };
    /* Copy the handle locally and publish it only after setup succeeds. This
     * keeps event callbacks from observing a half-initialized client. */
    esp_mqtt_client_handle_t client = esp_mqtt_client_init(&mqtt_config);
    esp_err_t err = client == NULL ? ESP_FAIL : ESP_OK;
    if (err == ESP_OK) {
        err = esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID,
                                             mqtt_event_handler, NULL);
    }
    if (err == ESP_OK) {
        s_client = client;
        s_active_ops = 0;
        xSemaphoreGive(s_lock);
        err = esp_mqtt_client_start(client);
        if (err != ESP_OK) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_client = NULL;
            s_connection_callback = NULL;
            s_message_callback = NULL;
            xSemaphoreGive(s_lock);
            (void) esp_mqtt_client_destroy(client);
        }
        return err;
    }
    if (client != NULL) {
        (void) esp_mqtt_client_destroy(client);
    }
    s_connection_callback = NULL;
    s_message_callback = NULL;
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t ha_mqtt_transport_stop(void)
{
    if (s_lock == NULL) {
        return ESP_OK;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    esp_mqtt_client_handle_t client = s_client;
    s_client = NULL;
    s_connected = false;
    s_connection_callback = NULL;
    s_message_callback = NULL;
    s_callback_context = NULL;
    xSemaphoreGive(s_lock);

    /* Drain in-flight publish/subscribe calls before stopping/destroying client */
    for (int i = 0; i < 50; i++) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const int ops = s_active_ops;
        xSemaphoreGive(s_lock);
        if (ops == 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    esp_err_t err = ESP_OK;
    if (client != NULL) {
        (void) esp_mqtt_client_stop(client);
        err = esp_mqtt_client_destroy(client);
    }
    return err;
}

esp_err_t ha_mqtt_transport_reconnect(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_mqtt_client_handle_t client = s_client;
    const bool connected = s_connected;
    xSemaphoreGive(s_lock);
    if (client == NULL || connected) {
        return ESP_FAIL;
    }
    return esp_mqtt_client_reconnect(client);
}

bool ha_mqtt_transport_is_started(void)
{
    if (s_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool started = s_client != NULL;
    xSemaphoreGive(s_lock);
    return started;
}

bool ha_mqtt_transport_is_connected(void)
{
    if (s_lock == NULL) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool connected = s_connected;
    xSemaphoreGive(s_lock);
    return connected;
}

int ha_mqtt_transport_publish(const char *topic, const char *payload, int qos,
                              bool retain)
{
    if (s_lock == NULL || topic == NULL || payload == NULL) {
        return -1;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_mqtt_client_handle_t client = s_client;
    const bool connected = s_connected;
    if (client == NULL || !connected) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_active_ops++;
    xSemaphoreGive(s_lock);

    const int result = esp_mqtt_client_publish(client, topic, payload, 0, qos, retain ? 1 : 0);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_active_ops--;
    xSemaphoreGive(s_lock);
    return result;
}

int ha_mqtt_transport_subscribe(const char *topic, int qos)
{
    if (s_lock == NULL || topic == NULL) {
        return -1;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_mqtt_client_handle_t client = s_client;
    const bool connected = s_connected;
    if (client == NULL || !connected) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_active_ops++;
    xSemaphoreGive(s_lock);

    const int result = esp_mqtt_client_subscribe(client, topic, qos);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_active_ops--;
    xSemaphoreGive(s_lock);
    return result;
}

int ha_mqtt_transport_unsubscribe(const char *topic)
{
    if (s_lock == NULL || topic == NULL) {
        return -1;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_mqtt_client_handle_t client = s_client;
    const bool connected = s_connected;
    if (client == NULL || !connected) {
        xSemaphoreGive(s_lock);
        return -1;
    }
    s_active_ops++;
    xSemaphoreGive(s_lock);

    const int result = esp_mqtt_client_unsubscribe(client, topic);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_active_ops--;
    xSemaphoreGive(s_lock);
    return result;
}
