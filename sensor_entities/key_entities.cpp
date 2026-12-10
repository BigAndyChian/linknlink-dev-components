#include "key_entities.h"

#include <cinttypes>
#include <cstdio>

#include "board_input.h"
#include "board_kv.h"
#include "board_led.h"
#include "entity_helpers.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/event/event.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/application.h"
#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network_status/network_status.h"
#include "nvs.h"
#include "nvs_flash.h"

using namespace esphome;

static const char *TAG = "key_ent";

#define BOARD_KV_LED_ENABLE_KEY "led_en"

static const char *const EVENT_SINGLE_CLICK = "single_click";
static const char *const EVENT_DOUBLE_CLICK = "double_click";
static const char *const EVENT_TRIPLE_CLICK = "triple_click";
static const char *const EVENT_QUADRUPLE_CLICK = "quadruple_click";
static const char *const EVENT_QUINTUPLE_CLICK = "quintuple_click";
static const char *const EVENT_LONG_PRESS = "long_press";
static const char *const EVENT_FACTORY_RESET = "long_press_5s";

static constexpr uint32_t KEY_POLL_MS = 20;
static constexpr uint32_t KEY_DEBOUNCE_MS = 40;
static constexpr uint32_t KEY_LONG_PRESS_MS = 1000;
static constexpr uint32_t KEY_FACTORY_RESET_MS = 5000;
static constexpr uint32_t KEY_MULTI_CLICK_GAP_MS = 500;

namespace {

class StatusLedSwitch final : public switch_::Switch {
 public:
  void write_state(bool state) override {
    LED_set_enabled(state);
    uint8_t val = state ? 1U : 0U;
    (void) board_kv_set(BOARD_KV_APP_NAMESPACE, BOARD_KV_LED_ENABLE_KEY, &val, sizeof(val));
    this->publish_state(state);
  }
};

struct KeyGesture {
  board_input_key_t key;
  const char *name;
  const char *object_id;
  const char *icon;
  event::Event *entity;
  binary_sensor::BinarySensor *binary_entity;
  bool raw_pressed;
  bool stable_pressed;
  bool long_press_fired;
  bool factory_reset_armed;
  bool clicks_pending;
  uint8_t click_count;
  uint32_t debounce_ms;
  uint32_t press_start_ms;
  uint32_t last_release_ms;
};

KeyGesture s_key = {
    BOARD_INPUT_KEY1, "KEY", "key1", "mdi:gesture-tap-button",
    nullptr, nullptr, false, false, false, false, false, 0, 0, 0, 0,
};
StatusLedSwitch *s_led_switch = nullptr;

void esphome_wipe_wifi_credentials()
{
  ESP_LOGI(TAG, "Wiping ESPHome Wi-Fi credentials...");
  if (wifi::global_wifi_component != nullptr) {
    wifi::global_wifi_component->clear_sta();
  }

  nvs_handle_t handle;
  if (nvs_open("esphome", NVS_READWRITE, &handle) == ESP_OK) {
    char key_buf[16];
    const uint32_t hashes[] = {
        88491487UL,
        88491488UL,
        App.get_config_version_hash(),
        App.get_config_version_hash() + 1,
    };
    for (uint32_t h : hashes) {
      std::snprintf(key_buf, sizeof(key_buf), "%" PRIu32, h);
      (void) nvs_erase_key(handle, key_buf);
    }
    (void) nvs_commit(handle);
    nvs_close(handle);
  }

  const esp_err_t err = esp_wifi_restore();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "esp_wifi_restore returned %s", esp_err_to_name(err));
  }
}

void perform_factory_reset()
{
  ESP_LOGW(TAG, "Factory reset triggered: wiping NVS, Wi-Fi, IR codes, MQTT & radar settings...");
  network_status_on_factory_reset();
  LED_set_enabled(true);
  (void) LED_set(LED_GREEN, LED_OFF, 0, 0, 0, true);
  (void) LED_set(LED_RED, LED_BLINK, 150, 150, 5, true);
  (void) LED_set(LED_BLUE, LED_BLINK, 150, 150, 5, true);

  esphome_wipe_wifi_credentials();
  (void) board_kv_erase();
  (void) nvs_flash_erase();

  vTaskDelay(pdMS_TO_TICKS(1500));
  esp_restart();
}

void fire_event(KeyGesture *key, const char *event_type)
{
  if (key == nullptr || key->entity == nullptr || event_type == nullptr) {
    return;
  }
  key->entity->trigger(event_type);
  ESP_LOGI(TAG, "%s %s", key->name, event_type);
}

void flush_clicks(KeyGesture *key)
{
  if (!key->clicks_pending || key->click_count == 0) {
    key->clicks_pending = false;
    key->click_count = 0;
    return;
  }
  switch (key->click_count) {
  case 1:
    fire_event(key, EVENT_SINGLE_CLICK);
    break;
  case 2:
    fire_event(key, EVENT_DOUBLE_CLICK);
    break;
  case 3:
    fire_event(key, EVENT_TRIPLE_CLICK);
    break;
  case 4:
    fire_event(key, EVENT_QUADRUPLE_CLICK);
    break;
  default:
    fire_event(key, EVENT_QUINTUPLE_CLICK);
    break;
  }
  key->clicks_pending = false;
  key->click_count = 0;
}

void poll_key(KeyGesture *key, uint32_t now)
{
  const bool raw = board_input_key_pressed(key->key);
  if (raw != key->raw_pressed) {
    key->raw_pressed = raw;
    key->debounce_ms = now;
  }
  if ((now - key->debounce_ms) < KEY_DEBOUNCE_MS) {
    return;
  }

  if (raw == key->stable_pressed) {
    if (key->stable_pressed && !key->long_press_fired &&
        (now - key->press_start_ms) >= KEY_LONG_PRESS_MS) {
      key->long_press_fired = true;
      key->clicks_pending = false;
      key->click_count = 0;
      fire_event(key, EVENT_LONG_PRESS);
    }
    if (key->stable_pressed && !key->factory_reset_armed &&
        (now - key->press_start_ms) >= KEY_FACTORY_RESET_MS) {
      key->factory_reset_armed = true;
      fire_event(key, EVENT_FACTORY_RESET);
      ESP_LOGW(TAG, "Factory reset armed (5s hold) - release button to execute");
      LED_set_enabled(true);
      (void) LED_set(LED_BLUE, LED_OFF, 0, 0, 0, true);
      (void) LED_set(LED_GREEN, LED_OFF, 0, 0, 0, true);
      (void) LED_set(LED_RED, LED_ON, 0, 0, 0, true);
    }
    if (key->clicks_pending && (now - key->last_release_ms) >= KEY_MULTI_CLICK_GAP_MS) {
      flush_clicks(key);
    }
    return;
  }

  key->stable_pressed = raw;
  if (key->binary_entity != nullptr) {
    key->binary_entity->publish_state(raw);
  }
  if (raw) {
    key->press_start_ms = now;
    key->long_press_fired = false;
    key->factory_reset_armed = false;
    return;
  }

  if (key->factory_reset_armed) {
    perform_factory_reset();
    return;
  }

  if (key->long_press_fired) {
    key->clicks_pending = false;
    key->click_count = 0;
    return;
  }

  if (key->click_count < 5) {
    key->click_count++;
  }
  key->last_release_ms = now;
  key->clicks_pending = true;
  if (key->click_count >= 5) {
    flush_clicks(key);
  }
}

class KeyPublisher final : public PollingComponent {
 public:
  KeyPublisher() : PollingComponent(KEY_POLL_MS) {}
  void update() override {
    poll_key(&s_key, millis());
  }
};

}  // namespace

extern "C" void device_factory_reset_and_reboot(void)
{
  perform_factory_reset();
}

extern "C" void key_entities_register(void)
{
  if (s_key.entity != nullptr) {
    return;
  }

  (void) board_input_init();

  s_key.entity = new event::Event();
  EntityHelper::configure(s_key.entity, s_key.name, s_key.object_id);
  EntityHelper::set_disabled_by_default(s_key.entity, false);
  EntityHelper::set_icon(s_key.entity, s_key.icon);
  EntityHelper::set_device_class(s_key.entity, "button");
  s_key.entity->set_event_types({EVENT_SINGLE_CLICK, EVENT_DOUBLE_CLICK, EVENT_TRIPLE_CLICK,
                                 EVENT_QUADRUPLE_CLICK, EVENT_QUINTUPLE_CLICK,
                                 EVENT_LONG_PRESS, EVENT_FACTORY_RESET});
  EntityHelper::set_entity_category(s_key.entity, ENTITY_CATEGORY_NONE);
  App.register_event(s_key.entity);
  EntityHelper::setup_callbacks(s_key.entity);

  s_key.binary_entity = new binary_sensor::BinarySensor();
  EntityHelper::configure(s_key.binary_entity, "Button", "button_state");
  EntityHelper::set_disabled_by_default(s_key.binary_entity, false);
  EntityHelper::set_icon(s_key.binary_entity, "mdi:radiobox-marked");
  EntityHelper::set_entity_category(s_key.binary_entity, ENTITY_CATEGORY_DIAGNOSTIC);
  App.register_binary_sensor(s_key.binary_entity);
  EntityHelper::setup_callbacks(s_key.binary_entity);
  s_key.binary_entity->publish_state(board_input_key_pressed(BOARD_INPUT_KEY1));

  uint8_t led_en = 1U;
  size_t len = sizeof(led_en);
  if (board_kv_get(BOARD_KV_APP_NAMESPACE, BOARD_KV_LED_ENABLE_KEY, &led_en, &len) && len == sizeof(led_en)) {
    LED_set_enabled(led_en != 0U);
  } else {
    LED_set_enabled(true);
  }
  s_led_switch = new StatusLedSwitch();
  EntityHelper::configure(s_led_switch, "Status LED", "status_led");
  EntityHelper::set_disabled_by_default(s_led_switch, false);
  EntityHelper::set_icon(s_led_switch, "mdi:led-on");
  EntityHelper::set_entity_category(s_led_switch, ENTITY_CATEGORY_CONFIG);
  App.register_switch(s_led_switch);
  EntityHelper::setup_callbacks(s_led_switch);
  s_led_switch->publish_state(LED_is_enabled());

  AppHelper::register_component(new KeyPublisher());
  ESP_LOGI(TAG, "registered GPIO18 button entities and Status LED switch");
}
