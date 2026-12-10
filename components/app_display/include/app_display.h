// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_err.h"
#include "esp_gsp_esp_lcd.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize the BSP display and optional touch; fill non-NULL out_config.
 * Call once at boot before GSP; hardware ownership and timing: ../README.md.
 * Returns ESP_OK or an initialization error; output unchanged on failure. */
esp_err_t app_display_init(esp_gsp_esp_lcd_config_t *out_config);

/** Fingers on the glass at the last touch read (0..2). Stale after the last
 * finger lifts; read it only while GSP reports the pointer pressed. */
uint8_t app_display_touch_fingers(void);

#ifdef __cplusplus
}
#endif
