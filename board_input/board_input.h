#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOARD_INPUT_KEY1 = 0,
    BOARD_INPUT_KEY2,
    BOARD_INPUT_KEY3,
} board_input_key_t;

esp_err_t board_input_init(void);
bool board_input_key_is_present(board_input_key_t key);
bool board_input_key_pressed(board_input_key_t key);

#ifdef __cplusplus
}
#endif
