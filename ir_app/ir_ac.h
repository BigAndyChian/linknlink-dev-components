#pragma once

#ifdef __cplusplus

#include "esphome.h"
#include "entity_helpers.h"
#include "esphome/core/helpers.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/remote_base/remote_base.h"
#include "esphome/components/remote_transmitter/remote_transmitter.h"
#include "esphome/components/climate/climate.h"
#include "esphome/components/climate_ir/climate_ir.h"
#include "ir_send_init.h"
#include <type_traits>

// Forward declarations needed for template
extern esphome::web_server::WebServer *web_server_webserver_id;

extern esphome::remote_base::RemoteReceiverBase *remote_receiver_id;

class IrAcDeleteButton : public esphome::button::Button {
 private:
  std::string ir_ac_id_;
  
 public:
  virtual ~IrAcDeleteButton() {}
  IrAcDeleteButton(const std::string &ir_ac_id) : ir_ac_id_(ir_ac_id) {}
  
  // Declared here, implemented in ir_ac.cpp
  void press_action() override; 
};

extern void IrAcRegisterIrAcDeleteButton(const char *ir_ac_id, esphome::Device *device, IrAcDeleteButton * delete_button, const char *ir_ac_delete_btn_id);
extern void IrAcRestoreAcStateFromFlash(esphome::climate::Climate *climate_id, const char *ac_object_id);
extern void IrAcSaveAcStateToFlash(esphome::climate::Climate *climate_id, const char *ir_ac_id);
extern void IrAcLearnEntitiesRegister(const char *ir_ac_id, esphome::Device *device);

// Global template function for AC climate setup
// MUST be in header for template instantiation to work across translation units
template<typename ClimateType>
void IrAcSetupAcClimate(ClimateType *climate_id, const char *ir_ac_name, const char *ir_ac_id, esphome::Device *device, IrAcDeleteButton * delete_button, const char *ir_ac_delete_btn_id)
{
    // Only register listener if the climate type supports RemoteReceiverListener
    if constexpr (std::is_convertible_v<ClimateType*, esphome::remote_base::RemoteReceiverListener*>) {
        remote_receiver_id->register_listener(climate_id);
    }

    // Basic setup
    esphome::EntityHelper::configure(climate_id, ir_ac_name, ir_ac_id);
    esphome::EntityHelper::set_disabled_by_default(climate_id, false);
    climate_id->set_supports_cool(true);
    climate_id->set_supports_heat(true);
    esphome::EntityHelper::set_icon(climate_id, "mdi:air-conditioner");

    climate_id->set_transmitter(remote_transmitter_id);

    // Initialize the climate object
    climate_id->setup();

    uint32_t device_id = esphome::fnv1_hash(std::string(ir_ac_name));
    device->set_device_id(device_id);
    device->set_name(ir_ac_name);
    device->set_area_id(0);
    esphome::App.register_device(device);

    esphome::EntityHelper::set_device(climate_id, device);

    // Register, then wire API / web / MQTT. Extra callback persists AC state.
    esphome::App.register_climate(climate_id);
    esphome::EntityHelper::setup_callbacks(climate_id);
    climate_id->add_on_state_callback([climate_id, ir_ac_id](esphome::climate::Climate &my_climate) {
        (void) my_climate;
        IrAcSaveAcStateToFlash(climate_id, ir_ac_id);
    });

    // Schedule client reconnection
    std::string timeout_id = "entity_reg_" + std::to_string(reinterpret_cast<uintptr_t>(climate_id));
    esphome::App.scheduler.set_timeout(nullptr, timeout_id.c_str(), 500, []() 
    {
        if (esphome::api::global_api_server != nullptr && esphome::api::global_api_server->is_connected())
        {
            esphome::ApiHelper::force_client_reconnect(esphome::api::global_api_server);
        }
    });
    
    IrAcRegisterIrAcDeleteButton(ir_ac_id, device, delete_button, ir_ac_delete_btn_id);

    IrAcRestoreAcStateFromFlash(climate_id, ir_ac_id);
    IrAcSaveAcStateToFlash(climate_id, ir_ac_id);
    
    IrAcLearnEntitiesRegister(ir_ac_id, device);
    
    ESP_LOGI("ir_ac", "Registered Ir AC entity: %s", ir_ac_name);
}

extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

void ir_ac_entities_register(void);

void ir_proto_parse(const int *irSrc, int size);

void ir_ac_notify_learned(const char *full_name, uint32_t frequency_hz, size_t count);

void ir_ac_notify_timeout(void);

void ir_ac_notify_cancel(void);

#ifdef __cplusplus
}
#endif
