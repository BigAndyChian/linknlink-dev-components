#pragma once

#include <esp_err.h>

#include "emotion_radar.h"

typedef esp_err_t (*emotion_radar_spi_reopen_fn_t)(void);

/**
 * Start the SPI2 Slave point-cloud receiver when
 * EMOTION_RADAR_ENABLE_SPI_POINT_CLOUD is enabled.
 */
esp_err_t emotion_radar_spi_start(emotion_radar_spi_reopen_fn_t reopen_fn);

/** Register or clear the user callback for decoded 0x0A08 point-cloud frames. */
esp_err_t emotion_radar_spi_register_callback(emotion_radar_point_cloud_cb_t cb,
                                              void *user_ctx);
