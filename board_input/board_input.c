#include "board_input.h"

#include "board_pins.h"
#include "driver/gpio.h"

static bool s_initialized;

static gpio_num_t key_gpio(board_input_key_t key)
{
    switch (key) {
    case BOARD_INPUT_KEY1:
        return BOARD_PIN_KEY1;
    case BOARD_INPUT_KEY2:
        return BOARD_PIN_KEY2;
    case BOARD_INPUT_KEY3:
        return BOARD_PIN_KEY3;
    default:
        return GPIO_NUM_NC;
    }
}

esp_err_t board_input_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }
    uint64_t mask = 0;
    const gpio_num_t keys[] = {BOARD_PIN_KEY1, BOARD_PIN_KEY2, BOARD_PIN_KEY3};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        if (keys[i] >= 0) {
            mask |= (1ULL << (uint32_t) keys[i]);
        }
    }

    if (mask == 0) {
        s_initialized = true;
        return ESP_OK;
    }

    const gpio_config_t config = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const esp_err_t err = gpio_config(&config);
    if (err == ESP_OK) {
        s_initialized = true;
    }
    return err;
}

bool board_input_key_is_present(board_input_key_t key)
{
    const gpio_num_t gpio = key_gpio(key);
    return gpio != GPIO_NUM_NC && gpio >= 0;
}

bool board_input_key_pressed(board_input_key_t key)
{
    const gpio_num_t gpio = key_gpio(key);
    if (gpio == GPIO_NUM_NC || gpio < 0) {
        return false;
    }
    if (!s_initialized && board_input_init() != ESP_OK) {
        return false;
    }
#ifdef BOARD_PIN_KEY_ACTIVE_LEVEL
    return gpio_get_level(gpio) == BOARD_PIN_KEY_ACTIVE_LEVEL;
#else
    return gpio_get_level(gpio) == 1;
#endif
}
