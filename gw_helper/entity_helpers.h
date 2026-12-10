#ifndef ENTITY_HELPERS_H
#define ENTITY_HELPERS_H
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/entity_base.h"
#include "esphome/core/helpers.h"

#ifndef HA_MQTT_COMP_T_DEFINED
#define HA_MQTT_COMP_T_DEFINED
typedef enum {
    HA_MQTT_COMP_SENSOR = 0,
    HA_MQTT_COMP_BINARY_SENSOR,
    HA_MQTT_COMP_TEXT_SENSOR,
    HA_MQTT_COMP_TEXT,
    HA_MQTT_COMP_SWITCH,
    HA_MQTT_COMP_SELECT,
    HA_MQTT_COMP_NUMBER,
    HA_MQTT_COMP_BUTTON,
    HA_MQTT_COMP_EVENT,
    HA_MQTT_COMP_CLIMATE,
    HA_MQTT_COMP_LIGHT,
    HA_MQTT_COMP_COVER,
    HA_MQTT_COMP_UPDATE,
    HA_MQTT_COMP_MAX
} ha_mqtt_comp_t;
#endif

extern "C" {
void ha_mqtt_bridge_notify_config(ha_mqtt_comp_t comp, uint32_t oid_hash);
void ha_mqtt_bridge_notify_state(ha_mqtt_comp_t comp, uint32_t oid_hash);
void ha_mqtt_bridge_notify_unconfig(ha_mqtt_comp_t comp, uint32_t oid_hash);
void ha_mqtt_bridge_device_set_available(uint32_t device_id, bool available);
void ha_mqtt_bridge_device_remove(uint32_t device_id);
}

#ifdef USE_API
#include "esphome/components/api/api_connection.h"
#include "esphome/components/api/api_server.h"
#endif

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_TEXT
#include "esphome/components/text/text.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_SWITCH
#include "esphome/components/switch/switch.h"
#endif
#ifdef USE_EVENT
#include "esphome/components/event/event.h"
#endif
#ifdef USE_SELECT
#include "esphome/components/select/select.h"
#endif
#ifdef USE_NUMBER
#include "esphome/components/number/number.h"
#endif
#ifdef USE_BUTTON
#include "esphome/components/button/button.h"
#endif
#ifdef USE_CLIMATE
#include "esphome/components/climate/climate.h"
#endif
#ifdef USE_COVER
#include "esphome/components/cover/cover.h"
#endif
#ifdef USE_LIGHT
#include "esphome/components/light/light_state.h"
#endif
#ifdef USE_UPDATE
#include "esphome/components/update/update_entity.h"
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
#include "esphome/components/web_server/web_server.h"
extern esphome::web_server::WebServer *web_server_webserver_id;
#endif

namespace esphome {

struct DeviceMetadata {
  std::string manufacturer;
  std::string model;
  std::string sw_version;
};

class DeviceMetadataStore {
 public:
  static DeviceMetadataStore &instance() {
    static DeviceMetadataStore s_inst;
    return s_inst;
  }

  void set_manufacturer(const esphome::Device *d, const char *val) {
    if (d) this->store_[d].manufacturer = (val ? val : "");
  }
  const char *get_manufacturer(const esphome::Device *d) {
    auto it = this->store_.find(d);
    return (it != this->store_.end()) ? it->second.manufacturer.c_str() : "";
  }

  void set_model(const esphome::Device *d, const char *val) {
    if (d) this->store_[d].model = (val ? val : "");
  }
  const char *get_model(const esphome::Device *d) {
    auto it = this->store_.find(d);
    return (it != this->store_.end()) ? it->second.model.c_str() : "";
  }

  void set_sw_version(const esphome::Device *d, const char *val) {
    if (d) this->store_[d].sw_version = (val ? val : "");
  }
  const char *get_sw_version(const esphome::Device *d) {
    auto it = this->store_.find(d);
    return (it != this->store_.end()) ? it->second.sw_version.c_str() : "";
  }

 private:
  std::unordered_map<const esphome::Device *, DeviceMetadata> store_;
};

inline void device_set_manufacturer(esphome::Device *d, const char *mfr) {
  DeviceMetadataStore::instance().set_manufacturer(d, mfr);
}
inline const char *device_get_manufacturer(const esphome::Device *d) {
  return DeviceMetadataStore::instance().get_manufacturer(d);
}
inline void device_set_model(esphome::Device *d, const char *model) {
  DeviceMetadataStore::instance().set_model(d, model);
}
inline const char *device_get_model(const esphome::Device *d) {
  return DeviceMetadataStore::instance().get_model(d);
}
inline void device_set_sw_version(esphome::Device *d, const char *ver) {
  DeviceMetadataStore::instance().set_sw_version(d, ver);
}
inline const char *device_get_sw_version(const esphome::Device *d) {
  return DeviceMetadataStore::instance().get_sw_version(d);
}

extern uint8_t register_dynamic_icon(const char *icon_str);
extern uint8_t register_dynamic_uom(const char *uom_str);
extern uint8_t register_dynamic_device_class(const char *dc_str);

namespace ha_mqtt_helper_detail {

inline void mqtt_notify_config(ha_mqtt_comp_t comp, EntityBase *obj) {
  if (obj == nullptr || obj->is_internal()) {
    return;
  }
  ha_mqtt_bridge_notify_config(comp, obj->get_object_id_hash());
}

inline void mqtt_notify_state(ha_mqtt_comp_t comp, EntityBase *obj) {
  if (obj == nullptr || obj->is_internal()) {
    return;
  }
  ha_mqtt_bridge_notify_state(comp, obj->get_object_id_hash());
}

inline void mqtt_notify_unconfig(ha_mqtt_comp_t comp, EntityBase *obj) {
  if (obj == nullptr) {
    return;
  }
  ha_mqtt_bridge_notify_unconfig(comp, obj->get_object_id_hash());
}

}  // namespace ha_mqtt_helper_detail

class EntityHelper : public esphome::EntityBase {
 public:
#ifdef USE_SENSOR
  static void setup_callbacks(esphome::sensor::Sensor *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](float state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_sensor_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_sensor_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_SENSOR, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_SENSOR, obj);
  }
#endif

#ifdef USE_BINARY_SENSOR
  static void setup_callbacks(esphome::binary_sensor::BinarySensor *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](bool state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_binary_sensor_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_binary_sensor_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_BINARY_SENSOR, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_BINARY_SENSOR, obj);
  }
#endif

#ifdef USE_TEXT
  static void setup_callbacks(esphome::text::Text *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](const std::string &state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_text_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_text_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_TEXT, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_TEXT, obj);
  }
#endif

#ifdef USE_TEXT_SENSOR
  static void setup_callbacks(esphome::text_sensor::TextSensor *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](const std::string &state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_text_sensor_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_text_sensor_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_TEXT_SENSOR, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_TEXT_SENSOR, obj);
  }
#endif

#ifdef USE_SWITCH
  static void setup_callbacks(esphome::switch_::Switch *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](bool state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_switch_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_switch_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_SWITCH, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_SWITCH, obj);
  }
#endif

#ifdef USE_SELECT
  static void setup_callbacks(esphome::select::Select *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](size_t index) {
      (void) index;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_select_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_select_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_SELECT, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_SELECT, obj);
  }
#endif

#ifdef USE_NUMBER
  static void setup_callbacks(esphome::number::Number *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](float state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_number_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_number_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_NUMBER, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_NUMBER, obj);
  }
#endif

#ifdef USE_BUTTON
  static void setup_callbacks(esphome::button::Button *obj) {
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_BUTTON, obj);
  }
#endif

#ifdef USE_EVENT
  static void setup_callbacks(esphome::event::Event *obj) {
    if (obj == nullptr) return;
    obj->add_on_event_callback([obj](esphome::StringRef event_type) {
      (void) event_type;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_event(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_event(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_EVENT, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_EVENT, obj);
  }
#endif

#ifdef USE_CLIMATE
  static void setup_callbacks(esphome::climate::Climate *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj](esphome::climate::Climate &state) {
      (void) state;
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_climate_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_climate_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_CLIMATE, obj);
    });
  }
#endif

#ifdef USE_COVER
  static void setup_callbacks(esphome::cover::Cover *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj]() {
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_cover_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_cover_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_COVER, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_COVER, obj);
  }
#endif

#ifdef USE_LIGHT
  class LightStateApiNotifier : public esphome::light::LightRemoteValuesListener {
   public:
    explicit LightStateApiNotifier(esphome::light::LightState *obj) : obj_(obj) {}
    void on_light_remote_values_update() override {
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_light_update(this->obj_);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_light_update(this->obj_);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_LIGHT, this->obj_);
    }
   private:
    esphome::light::LightState *obj_;
  };

  static void setup_callbacks(esphome::light::LightState *obj) {
    if (obj == nullptr) return;
    auto *notifier = new LightStateApiNotifier(obj);
    obj->add_remote_values_listener(notifier);
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_LIGHT, obj);
  }
#endif

#ifdef USE_UPDATE
  static void setup_callbacks(esphome::update::UpdateEntity *obj) {
    if (obj == nullptr) return;
    obj->add_on_state_callback([obj]() {
#ifdef USE_API
      if (esphome::api::global_api_server != nullptr) {
        esphome::api::global_api_server->on_update(obj);
      }
#endif
#if defined(USE_WEBSERVER) || defined(USE_WEB_SERVER)
      if (::web_server_webserver_id != nullptr) {
        ::web_server_webserver_id->on_update(obj);
      }
#endif
      ha_mqtt_helper_detail::mqtt_notify_state(HA_MQTT_COMP_UPDATE, obj);
    });
    ha_mqtt_helper_detail::mqtt_notify_config(HA_MQTT_COMP_UPDATE, obj);
  }
#endif

  static void configure(esphome::EntityBase *entity, const char *name, const char *object_id = nullptr) {
    uint32_t hash = 0;
    if (object_id != nullptr) {
      hash = esphome::fnv1_hash_object_id(object_id, std::strlen(object_id));
    } else if (name != nullptr) {
      hash = esphome::fnv1_hash_object_id(name, std::strlen(name));
    }
    reinterpret_cast<EntityHelper *>(entity)->configure_entity_(name, hash, 0);
  }

  static void set_name(esphome::EntityBase *entity, const char *name) {
    if (entity == nullptr) return;
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->name_ = esphome::StringRef(name);
    helper->flags_.has_own_name = true;
  }

  static void set_icon_index(esphome::EntityBase *entity, uint8_t icon_index) {
    if (entity == nullptr) return;
#ifdef USE_ENTITY_ICON
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->icon_idx_ = icon_index;
#endif
  }

  static void set_icon(esphome::EntityBase *entity, const char *ic_str) {
    if (entity == nullptr || ic_str == nullptr) return;
#ifdef USE_ENTITY_ICON
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->icon_idx_ = register_dynamic_icon(ic_str);
#endif
  }

  static void set_unit_of_measurement(esphome::EntityBase *entity, const char *uom_str) {
    if (entity == nullptr || uom_str == nullptr) return;
#ifdef USE_ENTITY_UNIT_OF_MEASUREMENT
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->uom_idx_ = register_dynamic_uom(uom_str);
#endif
  }

  static void set_device_class(esphome::EntityBase *entity, const char *dc_str) {
    if (entity == nullptr || dc_str == nullptr) return;
#ifdef USE_ENTITY_DEVICE_CLASS
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->device_class_idx_ = register_dynamic_device_class(dc_str);
#endif
  }

  static void set_entity_category(esphome::EntityBase *entity, esphome::EntityCategory category) {
    if (entity == nullptr) return;
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->flags_.entity_category = category;
  }

  static void set_disabled_by_default(esphome::EntityBase *entity, bool disabled) {
    if (entity == nullptr) return;
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->flags_.disabled_by_default = disabled;
  }

#ifdef USE_DEVICES
  static void set_device(esphome::EntityBase *entity, esphome::Device *device) {
    if (entity == nullptr) return;
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->set_device_(device);
  }
#endif

  static void set_internal(esphome::EntityBase *entity, bool internal) {
    if (entity == nullptr) return;
    auto *helper = reinterpret_cast<EntityHelper *>(entity);
    helper->flags_.internal = internal;
  }
};

class AppHelper : public Application {
 public:
  template<typename T> static void register_component(T *comp) {
    if (comp == nullptr) return;
    reinterpret_cast<AppHelper *>(&App)->register_component_(comp);
  }

  template<typename T, typename Vec>
  static void remove_from_vector(Vec &vec, T *item) {
    auto it = std::remove(vec.begin(), vec.end(), item);
    vec.assign(vec.begin(), it);
  }

#ifdef USE_EVENT
  static void unregister_event(esphome::event::Event *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_EVENT, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->events_, obj);
  }
#endif
#ifdef USE_BUTTON
  static void unregister_button(esphome::button::Button *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_BUTTON, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->buttons_, obj);
  }
#endif
#ifdef USE_BINARY_SENSOR
  static void unregister_binary_sensor(esphome::binary_sensor::BinarySensor *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_BINARY_SENSOR, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->binary_sensors_, obj);
  }
#endif
#ifdef USE_SENSOR
  static void unregister_sensor(esphome::sensor::Sensor *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_SENSOR, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->sensors_, obj);
  }
#endif
#ifdef USE_TEXT_SENSOR
  static void unregister_text_sensor(esphome::text_sensor::TextSensor *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_TEXT_SENSOR, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->text_sensors_, obj);
  }
#endif
#ifdef USE_SWITCH
  static void unregister_switch(esphome::switch_::Switch *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_SWITCH, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->switches_, obj);
  }
#endif
#ifdef USE_SELECT
  static void unregister_select(esphome::select::Select *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_SELECT, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->selects_, obj);
  }
#endif
#ifdef USE_NUMBER
  static void unregister_number(esphome::number::Number *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_NUMBER, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->numbers_, obj);
  }
#endif
#ifdef USE_CLIMATE
  static void unregister_climate(esphome::climate::Climate *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_CLIMATE, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->climates_, obj);
  }
#endif
#ifdef USE_COVER
  static void unregister_cover(esphome::cover::Cover *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_COVER, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->covers_, obj);
  }
#endif
#ifdef USE_LIGHT
  static void unregister_light(esphome::light::LightState *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_LIGHT, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->lights_, obj);
  }
#endif
#ifdef USE_DEVICES
  static void unregister_device(esphome::Device *obj) {
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->devices_, obj);
  }
#endif
#ifdef USE_TEXT
  static void unregister_text(esphome::text::Text *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_TEXT, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->texts_, obj);
  }
#endif
#ifdef USE_UPDATE
  static void unregister_update(esphome::update::UpdateEntity *obj) {
    ha_mqtt_helper_detail::mqtt_notify_unconfig(HA_MQTT_COMP_UPDATE, obj);
    remove_from_vector(reinterpret_cast<AppHelper *>(&App)->updates_, obj);
  }
#endif
};

#ifdef USE_API
class ApiHelper {
 public:
  static void force_client_reconnect(esphome::api::APIServer *server) {
    if (server == nullptr) return;
    for (auto &client : server->active_clients()) {
      if (client) {
        client->on_fatal_error();
      }
    }
  }
};
#endif

}  // namespace esphome

#endif
