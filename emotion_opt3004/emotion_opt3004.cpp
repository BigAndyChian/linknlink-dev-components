#include "emotion_opt3004.h"

#include <inttypes.h>

#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sdkconfig.h>

namespace {

constexpr char kTag[] = "emotion_opt3004";
#ifdef CONFIG_EMOTION_ESP32_ULTRA_8MB_NO_OTA
constexpr gpio_num_t kSdaGpio = GPIO_NUM_11;
constexpr gpio_num_t kSclGpio = GPIO_NUM_12;
#elif defined(CONFIG_EMOTION_OPT3004_SDA_GPIO) && defined(CONFIG_EMOTION_OPT3004_SCL_GPIO)
constexpr gpio_num_t kSdaGpio = static_cast<gpio_num_t>(CONFIG_EMOTION_OPT3004_SDA_GPIO);
constexpr gpio_num_t kSclGpio = static_cast<gpio_num_t>(CONFIG_EMOTION_OPT3004_SCL_GPIO);
#else
constexpr gpio_num_t kSdaGpio = GPIO_NUM_17;
constexpr gpio_num_t kSclGpio = GPIO_NUM_16;
#endif
constexpr uint16_t kOpt3004Address = 0x44;
constexpr uint8_t kResultRegister = 0x00;
constexpr uint8_t kConfigurationRegister = 0x01;
constexpr uint8_t kManufacturerIdRegister = 0x7E;
constexpr uint16_t kExpectedManufacturerId = 0x5449;
constexpr uint16_t kContinuousConversionConfig = 0xCC10;
constexpr int kTransactionTimeoutMs = 100;
constexpr uint8_t kProbeAttempts = 3;

i2c_master_bus_handle_t s_bus = nullptr;
i2c_master_dev_handle_t s_device = nullptr;
SemaphoreHandle_t s_lock = nullptr;
bool s_initialized = false;

esp_err_t read_register(uint8_t reg, uint16_t *value)
{
    if (s_device == nullptr || value == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t data[2] = {};
    esp_err_t err = i2c_master_transmit_receive(s_device, &reg, sizeof(reg), data, sizeof(data),
                                                kTransactionTimeoutMs);
    if (err == ESP_OK) {
        *value = static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
    }
    return err;
}

esp_err_t write_register(uint8_t reg, uint16_t value)
{
    if (s_device == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }

    const uint8_t data[] = {
        reg,
        static_cast<uint8_t>(value >> 8),
        static_cast<uint8_t>(value & 0xFF),
    };
    return i2c_master_transmit(s_device, data, sizeof(data), kTransactionTimeoutMs);
}

esp_err_t configure_and_probe()
{
    esp_err_t last_error = ESP_FAIL;
    for (uint8_t attempt = 1; attempt <= kProbeAttempts; ++attempt) {
        uint16_t manufacturer_id = 0;
        last_error = read_register(kManufacturerIdRegister, &manufacturer_id);
        if (last_error == ESP_OK && manufacturer_id == kExpectedManufacturerId) {
            last_error = write_register(kConfigurationRegister, kContinuousConversionConfig);
            if (last_error != ESP_OK) {
                ESP_LOGW(kTag, "Failed to configure OPT3004 on attempt %u: %s", attempt,
                         esp_err_to_name(last_error));
            } else {
                uint16_t configuration = 0;
                last_error = read_register(kConfigurationRegister, &configuration);
                if (last_error == ESP_OK && configuration == kContinuousConversionConfig) {
                    ESP_LOGI(kTag, "OPT3004 detected, manufacturer=0x%04" PRIX16 ", config=0x%04" PRIX16,
                             manufacturer_id, configuration);
                    return ESP_OK;
                }
                ESP_LOGW(kTag, "OPT3004 configuration verification failed: 0x%04" PRIX16, configuration);
                last_error = ESP_ERR_INVALID_RESPONSE;
            }
        } else if (last_error == ESP_OK) {
            ESP_LOGW(kTag, "Unexpected OPT3004 manufacturer id 0x%04" PRIX16, manufacturer_id);
            last_error = ESP_ERR_NOT_FOUND;
        } else {
            ESP_LOGW(kTag, "OPT3004 probe attempt %u failed: %s", attempt, esp_err_to_name(last_error));
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return last_error;
}

void release_i2c()
{
    if (s_device != nullptr) {
        (void) i2c_master_bus_rm_device(s_device);
        s_device = nullptr;
    }
    if (s_bus != nullptr) {
        (void) i2c_del_master_bus(s_bus);
        s_bus = nullptr;
    }
    if (s_lock != nullptr) {
        vSemaphoreDelete(s_lock);
        s_lock = nullptr;
    }
}

} // namespace

extern "C" esp_err_t emotion_opt3004_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == nullptr) {
        return ESP_ERR_NO_MEM;
    }

    i2c_master_bus_config_t bus_config = {};
    bus_config.i2c_port = static_cast<i2c_port_num_t>(CONFIG_EMOTION_OPT3004_I2C_PORT);
    bus_config.sda_io_num = kSdaGpio;
    bus_config.scl_io_num = kSclGpio;
    bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_config.glitch_ignore_cnt = 7;
    bus_config.flags.enable_internal_pullup = true;

    esp_err_t err = i2c_new_master_bus(&bus_config, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Failed to create I2C bus on SDA=%d SCL=%d: %s", kSdaGpio,
                 kSclGpio, esp_err_to_name(err));
        release_i2c();
        return err;
    }

    i2c_device_config_t device_config = {};
    device_config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    device_config.device_address = kOpt3004Address;
    device_config.scl_speed_hz = CONFIG_EMOTION_OPT3004_I2C_FREQ_HZ;

    err = i2c_master_bus_add_device(s_bus, &device_config, &s_device);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Failed to add OPT3004 at 0x%02" PRIX16 ": %s", kOpt3004Address,
                 esp_err_to_name(err));
        release_i2c();
        return err;
    }

    err = configure_and_probe();
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "OPT3004 is not ready: %s", esp_err_to_name(err));
        release_i2c();
        return err;
    }

    s_initialized = true;
    ESP_LOGI(kTag, "Initialized source-firmware OPT3004 path on GPIO%d/GPIO%d", kSdaGpio,
             kSclGpio);
    return ESP_OK;
}

extern "C" bool emotion_opt3004_is_initialized(void)
{
    return s_initialized;
}

extern "C" esp_err_t emotion_opt3004_reconfigure(void)
{
    if (!s_initialized || s_lock == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(kTransactionTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    const esp_err_t err = write_register(kConfigurationRegister, kContinuousConversionConfig);
    xSemaphoreGive(s_lock);
    return err;
}

extern "C" esp_err_t emotion_opt3004_read_lux(int32_t *lux)
{
    if (!s_initialized || lux == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(kTransactionTimeoutMs)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    uint16_t raw = 0;
    esp_err_t err = read_register(kResultRegister, &raw);
    xSemaphoreGive(s_lock);
    if (err != ESP_OK) {
        return err;
    }

    // Migrated from soft_iic_dev.c: lux = 0.01 * 2^exponent * mantissa.
    const uint16_t exponent = static_cast<uint16_t>((raw >> 12) & 0x0F);
    const uint16_t mantissa = static_cast<uint16_t>(raw & 0x0FFF);
    const uint32_t lsb_scale = 1U << exponent;
    *lux = static_cast<int32_t>((lsb_scale * mantissa) / 100U);
    return ESP_OK;
}
