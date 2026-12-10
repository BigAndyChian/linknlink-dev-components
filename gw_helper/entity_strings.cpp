#include "esphome.h"

#include <mutex>
#include <string>
#include <vector>

namespace esphome {

static std::mutex s_string_mutex;

static std::vector<std::string> s_dynamic_dcs = {
  "",
  "temperature",
  "humidity",
  "illuminance",
  "connectivity",
  "battery",
  "signal_strength",
  "voltage",
  "current",
  "power",
  "energy",
  "atmospheric_pressure",
  "carbon_dioxide",
  "occupancy",
  "motion",
  "door",
  "moisture",
  "smoke",
  "gas",
  "vibration",
  "distance",
  "button",
  "switch"
};

uint8_t register_dynamic_device_class(const char *dc_str) {
    if (dc_str == nullptr || dc_str[0] == '\0') return 0;

    std::lock_guard<std::mutex> lock(s_string_mutex);
    for (size_t i = 1; i < s_dynamic_dcs.size(); i++) {
        if (s_dynamic_dcs[i] == dc_str) {
            return i;
        }
    }
    if (s_dynamic_dcs.size() < 255) {
        s_dynamic_dcs.push_back(std::string(dc_str));
        return s_dynamic_dcs.size() - 1;
    }
    return 0;
}

const char *entity_device_class_lookup(uint8_t index) {
    std::lock_guard<std::mutex> lock(s_string_mutex);
    if (index >= s_dynamic_dcs.size()) return "";
    return s_dynamic_dcs[index].c_str();
}

static std::vector<std::string> s_dynamic_uoms = {
  "",
  "%",
  "°C",
  "lx",
  "V",
  "A",
  "W",
  "kWh",
  "hPa",
  "ppm",
  "dBm",
  "m",
  "cm",
  "s",
  "ms"
};

uint8_t register_dynamic_uom(const char *uom_str) {
    if (uom_str == nullptr || uom_str[0] == '\0') return 0;

    std::lock_guard<std::mutex> lock(s_string_mutex);
    for (size_t i = 1; i < s_dynamic_uoms.size(); i++) {
        if (s_dynamic_uoms[i] == uom_str) {
            return i;
        }
    }
    if (s_dynamic_uoms.size() < 255) {
        s_dynamic_uoms.push_back(std::string(uom_str));
        return s_dynamic_uoms.size() - 1;
    }
    return 0;
}

const char *entity_uom_lookup(uint8_t index) {
    std::lock_guard<std::mutex> lock(s_string_mutex);
    if (index >= s_dynamic_uoms.size()) return "";
    return s_dynamic_uoms[index].c_str();
}

static std::vector<std::string> s_dynamic_icons;

uint8_t register_dynamic_icon(const char *icon_str) {
    if (icon_str == nullptr || icon_str[0] == '\0') return 0;

    std::lock_guard<std::mutex> lock(s_string_mutex);
    for (size_t i = 0; i < s_dynamic_icons.size(); i++) {
        if (s_dynamic_icons[i] == icon_str) {
            return i + 1;
        }
    }
    if (s_dynamic_icons.size() < 255) {
        s_dynamic_icons.push_back(std::string(icon_str));
        return s_dynamic_icons.size();
    }
    return 0;
}

const char *entity_icon_lookup(uint8_t index) {
    std::lock_guard<std::mutex> lock(s_string_mutex);
    if (index == 0 || index > s_dynamic_icons.size()) return "";
    return s_dynamic_icons[index - 1].c_str();
}

}  // namespace esphome
