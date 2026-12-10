#include "ir_proxy.h"

#include <memory>
#include <vector>

#include "esphome/core/application.h"
#include "esphome/core/log.h"
#include "esphome/components/api/api_server.h"
#include "esphome/components/ir_rf_proxy/ir_rf_proxy.h"
#include "esphome/components/remote_transmitter/remote_transmitter.h"
#include "entity_helpers.h"
#include "board_ir.h"
#include "board_led.h"
#include "ir_send_init.h"

static const char *const TAG = "ir_proxy";

namespace {

// Pure IR Transmitter entity (supports_transmitter = true, supports_receiver = false)
// Home Assistant discovers this as an InfraredEmitterEntity (device_class: emitter).
class UltraInfraredTransmitter : public esphome::infrared::Infrared {
 public:
  UltraInfraredTransmitter() = default;

  void setup() override {
    this->set_supports_transmitter(this->has_transmitter());
    this->set_supports_receiver(false);
  }

 protected:
  bool control(const esphome::infrared::InfraredCall &call) override {
    // Visual optical feedback (brief red blink on LED2)
    (void) LED_set(LED2_GREEN, LED_OFF, 0, 0, 0, false);
    (void) LED_set(LED2_BLUE, LED_OFF, 0, 0, 0, false);
    (void) LED_set(LED2_RED, LED_BLINK, 100, 100, 2, true);

    // Disable receiver during transmission to avoid self-reception loop
    (void) board_ir_receive_enable(false);

    bool res = esphome::infrared::Infrared::control(call);

    (void) board_ir_receive_enable(true);
    return res;
  }
};

// Pure IR Receiver entity (supports_transmitter = false, supports_receiver = true)
// Home Assistant discovers this as an InfraredReceiverEntity (device_class: receiver).
class UltraInfraredReceiver : public esphome::infrared::Infrared {
 public:
  UltraInfraredReceiver() = default;

  void setup() override {
    this->set_supports_transmitter(false);
    this->set_supports_receiver(true);
    this->get_traits().set_receiver_frequency_hz(38000U);
  }
};

static UltraInfraredTransmitter *s_ir_tx_proxy = nullptr;
static UltraInfraredReceiver *s_ir_rx_proxy = nullptr;

}  // namespace

extern "C" void ir_proxy_init(void)
{
    if (s_ir_tx_proxy != nullptr) {
        return;
    }

    // Ensure underlying RMT transmitter is initialized
    ir_send_init();

    // 1. Register Infrared Transmitter (Emitter) entity for Home Assistant consumer integrations (Dyson, TVs, etc.)
    s_ir_tx_proxy = new UltraInfraredTransmitter();
    esphome::EntityHelper::configure(s_ir_tx_proxy, "IR Transmitter", "ir_transmitter");
    esphome::EntityHelper::set_icon(s_ir_tx_proxy, "mdi:remote");
    esphome::EntityHelper::set_internal(s_ir_tx_proxy, false);

    if (remote_transmitter_id != nullptr) {
        s_ir_tx_proxy->set_transmitter(remote_transmitter_id);
    }

    esphome::App.register_infrared(s_ir_tx_proxy);
    esphome::AppHelper::register_component(s_ir_tx_proxy);
    s_ir_tx_proxy->setup();

    // 2. Register Infrared Receiver entity for capturing signals into Home Assistant
    s_ir_rx_proxy = new UltraInfraredReceiver();
    esphome::EntityHelper::configure(s_ir_rx_proxy, "IR Receiver", "ir_receiver");
    esphome::EntityHelper::set_icon(s_ir_rx_proxy, "mdi:signal");
    esphome::EntityHelper::set_internal(s_ir_rx_proxy, false);

    esphome::App.register_infrared(s_ir_rx_proxy);
    esphome::AppHelper::register_component(s_ir_rx_proxy);
    s_ir_rx_proxy->setup();

    ESP_LOGI(TAG, "Infrared Proxies initialized: tx=%s, rx=true",
             s_ir_tx_proxy->has_transmitter() ? "true" : "false");
}

extern "C" void ir_proxy_on_receive(const int32_t *durations, size_t count)
{
    if (s_ir_rx_proxy == nullptr || durations == nullptr || count == 0) {
        return;
    }

#if defined(USE_API) && defined(USE_IR_RF)
    if (esphome::api::global_api_server != nullptr && esphome::api::global_api_server->is_connected()) {
        // Durations from board_ir are positive alternating carrier-mark / carrier-space microseconds.
        // ESPHome expects mark as positive (>0) and space as negative (<0).
        auto timings = std::make_shared<std::vector<int32_t>>(count);
        for (size_t i = 0; i < count; ++i) {
            (*timings)[i] = ((i & 1U) == 0U) ? durations[i] : -durations[i];
        }

        // APIServer/APIConnection is not thread-safe; defer socket writes onto the main ESPHome loop.
        esphome::App.scheduler.set_timeout(
            s_ir_rx_proxy, static_cast<const char *>(nullptr), 0, [timings]() {
            if (s_ir_rx_proxy == nullptr || esphome::api::global_api_server == nullptr ||
                !esphome::api::global_api_server->is_connected()) {
                return;
            }
#ifdef USE_DEVICES
            uint32_t device_id = s_ir_rx_proxy->get_device_id();
#else
            uint32_t device_id = 0U;
#endif
            esphome::api::global_api_server->send_infrared_rf_receive_event(
                device_id, s_ir_rx_proxy->get_object_id_hash(), timings.get()
            );
            ESP_LOGD(TAG, "Forwarded %zu IR timings to Home Assistant API", timings->size());
        });
    }
#endif
}
