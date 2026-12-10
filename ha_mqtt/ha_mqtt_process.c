#include "ha_mqtt_process.h"

#include <stdio.h>
#include <string.h>

#include "app_init.h"
#include "app_util.h"
#include "board_network.h"
#include "board_settings.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ha_mqtt_bridge.h"
#include "ha_mqtt_entities.h"
#include "ha_mqtt_queue.h"
#include "ha_mqtt_topic.h"
#include "ha_mqtt_transport.h"

static const char *TAG = "ha_mqtt";
static TaskHandle_t s_task;
static volatile bool s_quit;
static volatile bool s_need_discovery;
static char s_uri[192];
static char s_client_id[65];
static char s_lwt_topic[HA_MQTT_TOPIC_MAX];

bool g_ha_mqtt_online;

static bool topic_is_retained(const char *topic)
{
    if (topic == NULL || topic[0] == '\0') {
        return false;
    }
    const size_t len = strlen(topic);
    static const char k_config[] = "/config";
    static const char k_available[] = "/available";
    if (len >= sizeof(k_config) - 1U &&
        strcmp(topic + len - (sizeof(k_config) - 1U), k_config) == 0) {
        return true;
    }
    if (len >= sizeof(k_available) - 1U &&
        strcmp(topic + len - (sizeof(k_available) - 1U), k_available) == 0) {
        return true;
    }
    return false;
}

static void publish_availability(const char *payload)
{
    char topic[HA_MQTT_TOPIC_MAX];
    if (!ha_mqtt_topic_available(topic, sizeof(topic))) {
        return;
    }
    ha_mqtt_publish_ex(topic, payload, QOS0, true);
}

static void subscribe_runtime_topics(void)
{
    char topic[HA_MQTT_TOPIC_MAX];
    if (ha_mqtt_topic_command_wildcard(topic, sizeof(topic), 0U)) {
        ha_mqtt_subscribe(topic);
    }
    if (ha_mqtt_topic_command_wildcard(topic, sizeof(topic), 1U)) {
        ha_mqtt_subscribe(topic);
    }
    ha_mqtt_subscribe(HA_MQTT_STATUS_TOPIC);
}

static void mqtt_connection_callback(bool connected, void *context)
{
    (void) context;
    g_ha_mqtt_online = connected;
    ha_mqtt_entities_status_update();
    ESP_LOGI(TAG, "MQTT %s", connected ? "connected" : "disconnected");
    if (connected) {
        s_need_discovery = true;
    } else {
        ha_mqtt_queue_clear();
    }
}

static void mqtt_message_callback(const char *topic, const char *payload, void *context)
{
    (void) context;
    if (topic == NULL || payload == NULL) {
        return;
    }
    if (strcmp(topic, HA_MQTT_STATUS_TOPIC) == 0) {
        /* Home Assistant finished starting (or reconnected to the broker) and
         * is ready to accept discovery again. */
        if (strcmp(payload, "online") == 0) {
            ESP_LOGI(TAG, "Home Assistant is online, rediscovering");
            s_need_discovery = true;
        }
        return;
    }
    (void) ha_mqtt_bridge_handle_command(topic, payload);
}

static char *s_ca_cert;

static bool is_ip_address(const char *host)
{
    if (host == NULL || host[0] == '\0') {
        return false;
    }
    const char *p = strstr(host, "://");
    if (p != NULL) {
        p += 3;
    } else {
        p = host;
    }
    char buf[64];
    size_t i = 0;
    while (*p != '\0' && *p != ':' && *p != '/' && i < sizeof(buf) - 1) {
        buf[i++] = *p++;
    }
    buf[i] = '\0';

    int dots = 0;
    int digits = 0;
    int val = 0;
    for (size_t j = 0; j <= i; ++j) {
        char c = buf[j];
        if (c >= '0' && c <= '9') {
            digits++;
            val = val * 10 + (c - '0');
            if (val > 255) {
                return false;
            }
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || digits > 3) {
                return false;
            }
            if (c == '.') {
                dots++;
            }
            digits = 0;
            val = 0;
        } else {
            return false;
        }
    }
    return (dots == 3);
}

static bool make_mqtt_config(const board_settings_mqtt_t *settings,
                             ha_mqtt_transport_config_t *config)
{
    if (settings == NULL || config == NULL || settings->broker_url[0] == '\0') {
        return false;
    }
    uint16_t port = settings->port;
    if (port == 0U) {
        port = settings->use_tls ? 8883U : 1883U;
    }

    const char *schema = settings->use_tls ? "mqtts" : "mqtt";
    if (strncmp(settings->broker_url, "mqtt://", 7) == 0 ||
        strncmp(settings->broker_url, "mqtts://", 8) == 0) {
        snprintf(s_uri, sizeof(s_uri), "%s:%u", settings->broker_url, port);
    } else {
        snprintf(s_uri, sizeof(s_uri), "%s://%s:%u", schema, settings->broker_url, port);
    }

    snprintf(s_client_id, sizeof(s_client_id), "%d_", GW_DEVTYPE);
    bin2hex(g_mac_addr, s_client_id + strlen(s_client_id), 6,
            sizeof(s_client_id) - strlen(s_client_id));
    if (!ha_mqtt_topic_available(s_lwt_topic, sizeof(s_lwt_topic))) {
        s_lwt_topic[0] = '\0';
    }
    memset(config, 0, sizeof(*config));
    config->uri = s_uri;
    config->username = settings->account;
    config->password = settings->password;
    config->client_id = s_client_id;
    config->lwt_topic = s_lwt_topic[0] != '\0' ? s_lwt_topic : NULL;
    config->lwt_message = "offline";
    config->lwt_qos = 0;
    config->lwt_retain = true;

    /* TLS configuration */
    config->use_tls = (settings->use_tls != 0U);
    config->use_crt_bundle = (settings->tls_verify_mode == BOARD_SETTINGS_MQTT_TLS_VERIFY_CA_BUNDLE);

    /* Automatically detect if broker is an IP address or if verify mode is NONE.
     * In either case, automatically skip Common Name validation to prevent hostname mismatch. */
    bool is_ip = is_ip_address(settings->broker_url);
    config->skip_cert_cn_check = (settings->skip_cert_cn_check != 0U) ||
                                 is_ip ||
                                 (settings->tls_verify_mode == BOARD_SETTINGS_MQTT_TLS_VERIFY_NONE);

    if (config->use_tls) {
        ESP_LOGI(TAG, "TLS config: mode=%u, skip_cn=%d (is_ip=%d)",
                 settings->tls_verify_mode, config->skip_cert_cn_check, is_ip);
    }

    if (config->use_tls && settings->tls_verify_mode == BOARD_SETTINGS_MQTT_TLS_VERIFY_CUSTOM_CA) {
        if (s_ca_cert == NULL) {
            s_ca_cert = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (s_ca_cert == NULL) {
                s_ca_cert = malloc(4096);
            }
        }
        size_t ca_len = 0U;
        if (s_ca_cert != NULL &&
            board_settings_get_mqtt_ca_cert(s_ca_cert, 4096, &ca_len) == ESP_OK &&
            ca_len > 0U) {
            config->ca_cert = s_ca_cert;
            config->ca_cert_len = ca_len + 1U;
        } else {
            ESP_LOGW(TAG, "Custom CA requested but not found in NVS, fallback to bundle");
            config->use_crt_bundle = true;
        }
    }

    config->connection_callback = mqtt_connection_callback;
    config->message_callback = mqtt_message_callback;
    return true;
}

void ha_mqtt_publish_ex(const char *topic, const char *payload, int qos, bool retain)
{
    if (topic == NULL || payload == NULL) {
        return;
    }
    const int msg_id = ha_mqtt_transport_publish(topic, payload, qos, retain);
    if (msg_id < 0) {
        ESP_LOGW(TAG, "publish failed topic=%s", topic);
    } else if (board_settings_get_log_mask() & 0x01U) {
        ESP_LOGI(TAG, "publish topic=%s payload=%s", topic, payload);
    }
}

void ha_mqtt_publish(const char *topic, const char *payload, int qos)
{
    ha_mqtt_publish_ex(topic, payload, qos, topic_is_retained(topic));
}

void ha_mqtt_subscribe(const char *topic)
{
    const int msg_id = ha_mqtt_transport_subscribe(topic, QOS0);
    if (msg_id < 0) {
        ESP_LOGW(TAG, "subscribe failed topic=%s", topic != NULL ? topic : "(null)");
    }
}

void ha_mqtt_unsubscribe(const char *topic)
{
    const int msg_id = ha_mqtt_transport_unsubscribe(topic);
    if (msg_id < 0) {
        ESP_LOGW(TAG, "unsubscribe failed topic=%s", topic != NULL ? topic : "(null)");
    }
}

static void pump_queue(void)
{
    for (int i = 0; i < 8; i++) {
        const size_t pending = ha_mqtt_queue_pending();
        if (pending == 0U) {
            return;
        }
        ha_mqtt_queue_process();
        if (ha_mqtt_queue_pending() == pending) {
            /* Remaining items are delayed; wait for the next tick. */
            return;
        }
    }
}

static void stop_transport(bool announce_offline)
{
    if (!ha_mqtt_transport_is_started()) {
        g_ha_mqtt_online = false;
        ha_mqtt_entities_status_update();
        return;
    }
    if (announce_offline && ha_mqtt_transport_is_connected()) {
        publish_availability("offline");
    }
    (void) ha_mqtt_transport_stop();
    g_ha_mqtt_online = false;
    ha_mqtt_queue_clear();
    ha_mqtt_entities_status_update();
}

static void ha_mqtt_process(void *context)
{
    (void) context;
    TickType_t disconnected_since = 0;
    TickType_t last_reconnect_attempt = 0;

    while (true) {
        const bool busy = ha_mqtt_transport_is_connected() && ha_mqtt_queue_pending() > 0U;
        vTaskDelay(pdMS_TO_TICKS(busy ? 20 : 200));

        if (!board_network_is_connected()) {
            if (ha_mqtt_transport_is_started()) {
                stop_transport(false);
            }
            disconnected_since = 0;
            last_reconnect_attempt = 0;
            continue;
        }

        if (s_quit) {
            s_quit = false;
            stop_transport(true);
            disconnected_since = 0;
            last_reconnect_attempt = 0;
            continue;
        }

        if (!ha_mqtt_transport_is_started()) {
            board_settings_mqtt_t settings;
            if (board_settings_get_mqtt(&settings) != ESP_OK) {
                ESP_LOGW(TAG, "failed to load MQTT settings");
                continue;
            }

            ha_mqtt_transport_config_t config;
            const bool configured = make_mqtt_config(&settings, &config);
            if (!configured) {
                continue;
            }

            const esp_err_t err = ha_mqtt_transport_start(&config);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "MQTT start failed: %s", esp_err_to_name(err));
            }
            disconnected_since = xTaskGetTickCount();
            last_reconnect_attempt = disconnected_since;
            continue;
        }

        if (!ha_mqtt_transport_is_connected()) {
            const TickType_t now = xTaskGetTickCount();
            if (disconnected_since == 0) {
                disconnected_since = now;
                last_reconnect_attempt = now;
            } else if ((now - disconnected_since) >= pdMS_TO_TICKS(30000)) {
                /* Transport started but disconnected for >30s continuously while network is up.
                 * Completely restart transport to recover from any stuck socket/TLS state. */
                ESP_LOGW(TAG, "MQTT disconnected for >30s while network up, restarting transport");
                stop_transport(false);
                disconnected_since = 0;
                last_reconnect_attempt = 0;
            } else if ((now - last_reconnect_attempt) >= pdMS_TO_TICKS(5000)) {
                last_reconnect_attempt = now;
                ha_mqtt_transport_reconnect();
            }
            continue;
        }

        /* Connected: reset disconnected watchdog */
        disconnected_since = 0;
        last_reconnect_attempt = 0;

        if (!g_esphome_init_done) {
            continue;
        }

        if (s_need_discovery) {
            s_need_discovery = false;
            subscribe_runtime_topics();
            ha_mqtt_bridge_publish_available();
            ha_mqtt_bridge_publish_all();
        }

        pump_queue();
    }
}

void ha_mqtt_disconnect(void) { s_quit = true; }

void ha_mqtt_start(void)
{
    if (s_task != NULL) {
        return;
    }
    if (!ha_mqtt_queue_init()) {
        ESP_LOGE(TAG, "MQTT queue init failed");
        return;
    }

#define HA_MQTT_TASK_STACK_SIZE 4096U
    StaticTask_t *tcb = (StaticTask_t *) heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    StackType_t *stack = (StackType_t *) heap_caps_malloc(sizeof(StackType_t) * HA_MQTT_TASK_STACK_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (tcb && stack) {
        s_task = xTaskCreateStatic(ha_mqtt_process, "ha_mqtt", HA_MQTT_TASK_STACK_SIZE, NULL, 2, stack, tcb);
    }
    if (!s_task) {
        ESP_LOGE(TAG, "create MQTT task failed");
    }
}
