#include "ha_mqtt_process.h"
#include "ha_mqtt_entities.h"
#include "esphome/components/text/text.h"
#include "esphome/components/number/number.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"

#include "board_settings.h"
#include "entity_helpers.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

using namespace esphome;

static const char *TAG = "ha_mqtt_entities";

// Globals for entities
static text::Text *s_mqtt_broker_text = nullptr;
static text::Text *s_mqtt_user_text = nullptr;
static text::Text *s_mqtt_pass_text = nullptr;
static binary_sensor::BinarySensor *s_mqtt_status = nullptr;
static text::Text *s_mqtt_port_text = nullptr;
static text_sensor::TextSensor *s_mqtt_tls_mode_sensor = nullptr;

// Small helper subclasses to intercept control() calls and persist values
class HaMqttText : public text::Text {
    public:
    enum Param { BROKER, USER, PASS, PORT };
    explicit HaMqttText(Param p) : param_(p) {}

    protected:
    void control(const std::string &value) override {
        // Let the base class handle optimistic/persistence
        // template_::TemplateText::control(value);

        // Update KV storage
        board_settings_mqtt_t settings{};
        if (board_settings_get_mqtt(&settings) != ESP_OK) {
            ESP_LOGW(TAG, "Failed to load MQTT settings");
            return;
        }
        switch (this->param_) {
        case BROKER:
            snprintf(settings.broker_url, sizeof(settings.broker_url), "%s",
                     value.c_str());
            break;
        case USER:
            snprintf(settings.account, sizeof(settings.account), "%s", value.c_str());
            break;
        case PASS:
            snprintf(settings.password, sizeof(settings.password), "%s", value.c_str());
            break;
        case PORT:
            {
                // Validate: must be 1-5 digits
                const std::string &s = value;
                if (s.empty()) {
                    ESP_LOGW(TAG, "Port value empty");
                    return;
                }
                // Check length
                if (s.size() > 5) {
                    ESP_LOGW(TAG, "Port value too long: %s", s.c_str());
                    return;
                }
                // Ensure all digits
                for (char c : s) {
                    if (c < '0' || c > '9') {
                        ESP_LOGW(TAG, "Port value contains non-digit: %s", s.c_str());
                        return;
                    }
                }
                // Parse and clamp
                int v = atoi(s.c_str());
                if (v < 0) v = 0;
                if (v > 65535) v = 65535;
                settings.port = static_cast<uint16_t>(v);
            }
            break;
        }
        if (board_settings_set_mqtt(&settings) != ESP_OK) {
            ESP_LOGW(TAG, "Failed to persist MQTT settings");
            return;
        }
        // Reconnect so new params are used
        ha_mqtt_disconnect();
        printf("mqtt set: URL(%s), port(%d), account(%s), password(%s)\n",
               settings.broker_url, settings.port, settings.account,
               settings.password);
        ha_mqtt_entities_params_update();
    }

    private:
    Param param_;
};

extern "C" void ha_mqtt_entities_status_update(void) 
{
    if (s_mqtt_status != nullptr) 
    {
        s_mqtt_status->publish_state(g_ha_mqtt_online);
    }
}

extern "C" void ha_mqtt_entities_params_update(void) 
{
    board_settings_mqtt_t settings{};
    if (board_settings_get_mqtt(&settings) != ESP_OK) {
        ESP_LOGW(TAG, "Failed to refresh MQTT settings entities");
        return;
    }

    if (s_mqtt_broker_text != nullptr && s_mqtt_port_text != nullptr) 
    {
        s_mqtt_broker_text->publish_state(std::string(settings.broker_url));
        s_mqtt_user_text->publish_state(std::string(settings.account));
        s_mqtt_pass_text->publish_state(std::string(settings.password));
        s_mqtt_port_text->publish_state(std::to_string(settings.port));
    }

    if (s_mqtt_tls_mode_sensor != nullptr) {
        std::string mode_str;
        if (!settings.use_tls) {
            mode_str = "Disabled";
        } else {
            size_t ca_len = 0;
            switch (settings.tls_verify_mode) {
            case BOARD_SETTINGS_MQTT_TLS_VERIFY_NONE:
                mode_str = "Insecure (No CA)";
                break;
            case BOARD_SETTINGS_MQTT_TLS_VERIFY_CA_BUNDLE:
                mode_str = "CA Bundle";
                break;
            case BOARD_SETTINGS_MQTT_TLS_VERIFY_CUSTOM_CA:
                if (board_settings_has_mqtt_ca_cert(&ca_len)) {
                    mode_str = "Custom CA (" + std::to_string(ca_len) + "B)";
                } else {
                    mode_str = "Custom CA (Not installed)";
                }
                break;
            default:
                mode_str = "Unknown";
                break;
            }
        }
        s_mqtt_tls_mode_sensor->publish_state(mode_str);
    }
}

extern "C" void ha_mqtt_entities_register(void) 
{
    board_settings_mqtt_t settings{};
    if (board_settings_get_mqtt(&settings) != ESP_OK) {
        ESP_LOGW(TAG, "Failed to load MQTT settings for entities");
    }

    // Broker (text)
    s_mqtt_broker_text = new HaMqttText(HaMqttText::BROKER);
    EntityHelper::configure(s_mqtt_broker_text, "MQTT Broker", "mqtt_broker");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_broker_text, false);
    s_mqtt_broker_text->traits.set_min_length(0);
    s_mqtt_broker_text->traits.set_max_length(sizeof(settings.broker_url) - 1);
    s_mqtt_broker_text->traits.set_mode(text::TEXT_MODE_TEXT);
    esphome::EntityHelper::set_entity_category(s_mqtt_broker_text, ::ENTITY_CATEGORY_CONFIG);
    esphome::EntityHelper::set_icon(s_mqtt_broker_text, "mdi:server-minus");
    App.register_text(s_mqtt_broker_text);
    EntityHelper::setup_callbacks(s_mqtt_broker_text);
    s_mqtt_broker_text->publish_state(std::string(settings.broker_url));

    // Username (text)
    s_mqtt_user_text = new HaMqttText(HaMqttText::USER);
    EntityHelper::configure(s_mqtt_user_text, "MQTT Username", "mqtt_username");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_user_text, false);
    s_mqtt_user_text->traits.set_min_length(0);
    s_mqtt_user_text->traits.set_max_length(sizeof(settings.account) - 1);
    s_mqtt_user_text->traits.set_mode(text::TEXT_MODE_TEXT);
    esphome::EntityHelper::set_icon(s_mqtt_user_text, "mdi:account");
    esphome::EntityHelper::set_entity_category(s_mqtt_user_text, ::ENTITY_CATEGORY_CONFIG);
    App.register_text(s_mqtt_user_text);
    EntityHelper::setup_callbacks(s_mqtt_user_text);
    s_mqtt_user_text->publish_state(std::string(settings.account));

    // Password (text, password mode)
    s_mqtt_pass_text = new HaMqttText(HaMqttText::PASS);
    EntityHelper::configure(s_mqtt_pass_text, "MQTT Password", "mqtt_password");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_pass_text, false);
    s_mqtt_pass_text->traits.set_min_length(0);
    s_mqtt_pass_text->traits.set_max_length(sizeof(settings.password) - 1);
    s_mqtt_pass_text->traits.set_mode(text::TEXT_MODE_PASSWORD);
    esphome::EntityHelper::set_icon(s_mqtt_pass_text, "mdi:account-key");
    esphome::EntityHelper::set_entity_category(s_mqtt_pass_text, ::ENTITY_CATEGORY_CONFIG);
    App.register_text(s_mqtt_pass_text);
    EntityHelper::setup_callbacks(s_mqtt_pass_text);
    s_mqtt_pass_text->publish_state(std::string(settings.password));

    // Port (text with numeric validation, max 5 digits)
    s_mqtt_port_text = new HaMqttText(HaMqttText::PORT);
    EntityHelper::configure(s_mqtt_port_text, "MQTT Port", "mqtt_port");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_port_text, false);
    s_mqtt_port_text->traits.set_min_length(1);
    s_mqtt_port_text->traits.set_max_length(5);
    s_mqtt_port_text->traits.set_pattern("^[0-9]{1,5}$");
    esphome::EntityHelper::set_entity_category(s_mqtt_port_text, ::ENTITY_CATEGORY_CONFIG);
    esphome::EntityHelper::set_icon(s_mqtt_port_text, "mdi:source-fork");
    App.register_text(s_mqtt_port_text);
    EntityHelper::setup_callbacks(s_mqtt_port_text);
    s_mqtt_port_text->publish_state(std::to_string(settings.port));

    // TLS Mode & Status Sensor
    s_mqtt_tls_mode_sensor = new text_sensor::TextSensor();
    EntityHelper::configure(s_mqtt_tls_mode_sensor, "MQTT TLS Mode", "mqtt_tls_mode");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_tls_mode_sensor, false);
    esphome::EntityHelper::set_icon(s_mqtt_tls_mode_sensor, "mdi:certificate-outline");
    esphome::EntityHelper::set_entity_category(s_mqtt_tls_mode_sensor, ::ENTITY_CATEGORY_DIAGNOSTIC);
    App.register_text_sensor(s_mqtt_tls_mode_sensor);
    EntityHelper::setup_callbacks(s_mqtt_tls_mode_sensor);

    s_mqtt_status = new binary_sensor::BinarySensor();
    EntityHelper::configure(s_mqtt_status, "MQTT Status", "s_mqtt_status");
    esphome::EntityHelper::set_disabled_by_default(s_mqtt_status, false);
    esphome::EntityHelper::set_device_class(s_mqtt_status, "connectivity");
    esphome::EntityHelper::set_entity_category(s_mqtt_status, ::ENTITY_CATEGORY_DIAGNOSTIC);
    esphome::EntityHelper::set_internal(s_mqtt_status, false);
    App.register_binary_sensor(s_mqtt_status);
    EntityHelper::setup_callbacks(s_mqtt_status);
    s_mqtt_status->publish_state(g_ha_mqtt_online);

    ha_mqtt_entities_params_update();

    ESP_LOGI(TAG, "HA MQTT entities registered");
}
