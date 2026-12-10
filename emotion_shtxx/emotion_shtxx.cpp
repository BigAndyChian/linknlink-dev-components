#include "emotion_shtxx.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include <driver/gpio.h>
#include <driver/usb_serial_jtag.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sdkconfig.h>

namespace {
constexpr char kTag[] = "emotion_shtxx";
constexpr uint8_t kAddress44 = 0x44;
constexpr uint8_t kAddress70 = 0x70;

struct soft_i2c_t {
    gpio_num_t scl;
    gpio_num_t sda;
    uint32_t delay_us;
};

soft_i2c_t s_i2c = {
    static_cast<gpio_num_t>(CONFIG_EMOTION_SHTXX_SCL_GPIO),
    static_cast<gpio_num_t>(CONFIG_EMOTION_SHTXX_SDA_GPIO),
    2,
};
SemaphoreHandle_t s_lock = nullptr;
std::atomic<emotion_shtxx_type_t> s_type{EMOTION_SHTXX_UNKNOWN};
bool s_bus_initialized = false;
bool s_probe_failure_logged = false;

void delay_us(uint32_t microseconds)
{
    const int64_t start = esp_timer_get_time();
    while (static_cast<uint32_t>(esp_timer_get_time() - start) < microseconds) {
    }
}

void set_output(gpio_num_t gpio)
{
    gpio_set_direction(gpio, GPIO_MODE_OUTPUT_OD);
}

void set_input(gpio_num_t gpio)
{
    gpio_set_direction(gpio, GPIO_MODE_INPUT);
}

void i2c_start()
{
    set_output(s_i2c.sda);
    gpio_set_level(s_i2c.sda, 1);
    gpio_set_level(s_i2c.scl, 1);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.sda, 0);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.scl, 0);
}

void i2c_stop()
{
    set_output(s_i2c.sda);
    gpio_set_level(s_i2c.sda, 0);
    gpio_set_level(s_i2c.scl, 0);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.scl, 1);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.sda, 1);
}

bool write_byte(uint8_t value)
{
    set_output(s_i2c.sda);
    for (uint8_t bit = 0; bit < 8; ++bit) {
        gpio_set_level(s_i2c.scl, 0);
        gpio_set_level(s_i2c.sda, (value & 0x80) != 0);
        delay_us(s_i2c.delay_us);
        gpio_set_level(s_i2c.scl, 1);
        delay_us(s_i2c.delay_us);
        value <<= 1;
    }
    gpio_set_level(s_i2c.scl, 0);
    set_input(s_i2c.sda);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.scl, 1);
    delay_us(s_i2c.delay_us);
    const bool ack = gpio_get_level(s_i2c.sda) == 0;
    gpio_set_level(s_i2c.scl, 0);
    set_output(s_i2c.sda);
    gpio_set_level(s_i2c.sda, 1);
    return ack;
}

uint8_t read_byte(bool nack)
{
    uint8_t value = 0;
    set_input(s_i2c.sda);
    for (uint8_t bit = 0; bit < 8; ++bit) {
        gpio_set_level(s_i2c.scl, 0);
        delay_us(s_i2c.delay_us);
        gpio_set_level(s_i2c.scl, 1);
        delay_us(s_i2c.delay_us);
        value = static_cast<uint8_t>((value << 1) | (gpio_get_level(s_i2c.sda) != 0));
    }
    gpio_set_level(s_i2c.scl, 0);
    set_output(s_i2c.sda);
    gpio_set_level(s_i2c.sda, nack ? 1 : 0);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.scl, 1);
    delay_us(s_i2c.delay_us);
    gpio_set_level(s_i2c.scl, 0);
    gpio_set_level(s_i2c.sda, 1);
    return value;
}

bool transmit(uint8_t address, const uint8_t *data, size_t size)
{
    i2c_start();
    bool ok = write_byte(static_cast<uint8_t>(address << 1));
    for (size_t i = 0; ok && i < size; ++i) {
        ok = write_byte(data[i]);
    }
    i2c_stop();
    return ok;
}

bool receive(uint8_t address, uint8_t *data, size_t size)
{
    i2c_start();
    bool ok = write_byte(static_cast<uint8_t>((address << 1) | 1));
    if (ok) {
        for (size_t i = 0; i < size; ++i) {
            data[i] = read_byte(i + 1 == size);
        }
    }
    i2c_stop();
    return ok;
}

uint8_t crc8(const uint8_t *data, size_t size)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x80) != 0 ? static_cast<uint8_t>((crc << 1) ^ 0x31)
                                     : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

bool valid_words(const uint8_t data[6])
{
    return crc8(data, 2) == data[2] && crc8(data + 3, 2) == data[5];
}

bool probe_sht4x()
{
    const uint8_t command = 0x89;
    uint8_t data[6] = {};
    return transmit(kAddress44, &command, 1) && receive(kAddress44, data, sizeof(data)) && valid_words(data);
}

bool probe_sht3x()
{
    const uint8_t command[] = {0xF3, 0x2D};
    uint8_t data[3] = {};
    return transmit(kAddress44, command, sizeof(command)) && receive(kAddress44, data, sizeof(data)) &&
           crc8(data, 2) == data[2];
}

bool probe_shtcx()
{
    const uint8_t command[] = {0xEF, 0xC8};
    uint8_t data[3] = {};
    return transmit(kAddress70, command, sizeof(command)) && receive(kAddress70, data, sizeof(data)) &&
           crc8(data, 2) == data[2];
}

esp_err_t read_locked(int32_t *temperature, int32_t *humidity)
{
    uint8_t data[6] = {};
    bool ok = false;
    const emotion_shtxx_type_t type = s_type.load();
    if (type == EMOTION_SHT4X) {
        const uint8_t command = 0xFD;
        ok = transmit(kAddress44, &command, 1);
        vTaskDelay(pdMS_TO_TICKS(10));
        ok = ok && receive(kAddress44, data, sizeof(data));
    } else if (type == EMOTION_SHT3X_44) {
        const uint8_t command[] = {0x24, 0x00};
        ok = transmit(kAddress44, command, sizeof(command));
        vTaskDelay(pdMS_TO_TICKS(100));
        ok = ok && receive(kAddress44, data, sizeof(data));
    } else if (type == EMOTION_SHTCX) {
        const uint8_t wake[] = {0x35, 0x17};
        const uint8_t measure[] = {0x78, 0x66};
        ok = transmit(kAddress70, wake, sizeof(wake));
        vTaskDelay(pdMS_TO_TICKS(100));
        ok = ok && transmit(kAddress70, measure, sizeof(measure));
        vTaskDelay(pdMS_TO_TICKS(100));
        ok = ok && receive(kAddress70, data, sizeof(data));
    }
    if (!ok || !valid_words(data)) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const int32_t raw_temperature = static_cast<int32_t>((data[0] << 8) | data[1]);
    const int32_t raw_humidity = static_cast<int32_t>((data[3] << 8) | data[4]);
    *temperature = (((21875 * raw_temperature) >> 13) - 45000) / 10;
    if (type == EMOTION_SHT4X) {
        *humidity = (((15625 * raw_humidity) >> 13) - 6000) / 10;
    } else {
        *humidity = ((12500 * raw_humidity) >> 13) / 10;
    }
    *humidity = std::max<int32_t>(0, std::min<int32_t>(10000, *humidity));
    return ESP_OK;
}

}

extern "C" esp_err_t emotion_shtxx_init(void)
{
    if (s_type.load() != EMOTION_SHTXX_UNKNOWN) {
        return ESP_OK;
    }
    /* GPIO19/20 are USB Serial/JTAG D-/D+. Reconfiguring them as GPIO while a
     * USB host is attached disturbs the bus and resets the chip, so defer the
     * probe until the cable is removed. */
    if (usb_serial_jtag_is_connected()) {
        if (!s_probe_failure_logged) {
            ESP_LOGW(kTag, "USB Serial/JTAG is connected; GPIO%d/GPIO%d reserved, SHTxx is deferred",
                     CONFIG_EMOTION_SHTXX_SDA_GPIO, CONFIG_EMOTION_SHTXX_SCL_GPIO);
            s_probe_failure_logged = true;
        }
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_bus_initialized) {
        gpio_config_t config = {};
        config.pin_bit_mask = (1ULL << s_i2c.scl) | (1ULL << s_i2c.sda);
        config.mode = GPIO_MODE_OUTPUT_OD;
        config.pull_up_en = GPIO_PULLUP_ENABLE;
        config.pull_down_en = GPIO_PULLDOWN_DISABLE;
        config.intr_type = GPIO_INTR_DISABLE;
        esp_err_t err = gpio_config(&config);
        if (err != ESP_OK) {
            return err;
        }
        gpio_set_level(s_i2c.scl, 1);
        gpio_set_level(s_i2c.sda, 1);
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == nullptr) {
            return ESP_ERR_NO_MEM;
        }
        s_bus_initialized = true;
    }

    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(500)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    const uint8_t reset = 0x06;
    (void)transmit(0, &reset, 1);
    for (uint8_t attempt = 0; attempt < 3 && s_type.load() == EMOTION_SHTXX_UNKNOWN; ++attempt) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (probe_sht4x()) {
            s_type.store(EMOTION_SHT4X);
        } else if (probe_sht3x()) {
            s_type.store(EMOTION_SHT3X_44);
        } else if (probe_shtcx()) {
            s_type.store(EMOTION_SHTCX);
        }
    }
    xSemaphoreGive(s_lock);

    if (s_type.load() == EMOTION_SHTXX_UNKNOWN) {
        if (!s_probe_failure_logged) {
            ESP_LOGW(kTag, "no SHT4x/SHT3x/SHTCx found on GPIO%d/GPIO%d",
                     CONFIG_EMOTION_SHTXX_SDA_GPIO, CONFIG_EMOTION_SHTXX_SCL_GPIO);
            s_probe_failure_logged = true;
        }
        return ESP_ERR_NOT_FOUND;
    }
    s_probe_failure_logged = false;
    ESP_LOGI(kTag, "SHTxx type=%d detected on GPIO%d/GPIO%d", static_cast<int>(s_type.load()),
             CONFIG_EMOTION_SHTXX_SDA_GPIO, CONFIG_EMOTION_SHTXX_SCL_GPIO);
    return ESP_OK;
}

extern "C" esp_err_t emotion_shtxx_read(int32_t *temperature_centi_c, int32_t *humidity_centi_percent)
{
    if (s_type.load() == EMOTION_SHTXX_UNKNOWN || s_lock == nullptr || temperature_centi_c == nullptr ||
        humidity_centi_percent == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(500)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = read_locked(temperature_centi_c, humidity_centi_percent);
    xSemaphoreGive(s_lock);
    return err;
}

extern "C" emotion_shtxx_type_t emotion_shtxx_type(void)
{
    return s_type.load();
}

extern "C" void emotion_shtxx_mark_disconnected(void)
{
    s_type.store(EMOTION_SHTXX_UNKNOWN);
}

extern "C" void emotion_shtxx_release_pins(void)
{
    if (s_type.load() != EMOTION_SHTXX_UNKNOWN) {
        ESP_LOGW(kTag, "refusing to release GPIO%d/GPIO%d while an SHTxx is detected",
                 CONFIG_EMOTION_SHTXX_SDA_GPIO, CONFIG_EMOTION_SHTXX_SCL_GPIO);
        return;
    }
    if (s_lock != nullptr && xSemaphoreTake(s_lock, pdMS_TO_TICKS(500)) != pdTRUE) {
        ESP_LOGW(kTag, "failed to lock the SHTxx bus before releasing its pins");
        return;
    }
    /* Reset both pins so the USB Serial/JTAG peripheral can claim them. Leaving
     * the open-drain GPIO driver attached keeps the pad driven and blocks USB. */
    gpio_reset_pin(s_i2c.scl);
    gpio_reset_pin(s_i2c.sda);
    s_bus_initialized = false;
    if (s_lock != nullptr) {
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(kTag, "GPIO%d/GPIO%d released for USB Serial/JTAG",
             CONFIG_EMOTION_SHTXX_SDA_GPIO, CONFIG_EMOTION_SHTXX_SCL_GPIO);
}
