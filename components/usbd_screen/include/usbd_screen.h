// SPDX-License-Identifier: Apache-2.0
// Callback-driven ESP-Iris hardware-JPEG screenshot backend.
// Decoupled from GSP, UI and camera internals so any ESP-Mosaico / ESP32-S31
// application can register fast PSRAM JPEG screenshots over UART or Wi-Fi.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef esp_err_t (*usbd_screen_capture_cb_t)(uint16_t *dst, uint32_t timeout_ms, void *ctx);
typedef esp_err_t (*usbd_screen_alt_jpeg_cb_t)(uint8_t *out, size_t cap, size_t *out_size, void *ctx);

typedef struct {
    uint16_t width;              /* default 480 */
    uint16_t height;             /* default 480 */
    uint8_t default_quality;     /* 1..100, default 92 */
    size_t jpeg_cap;             /* default 320 * 1024 */
    usbd_screen_capture_cb_t capture;
    void *capture_ctx;
    /* Optional alternate pre-encoded JPEG source (e.g. 640x480 camera peek). */
    uint16_t alt_width;
    uint16_t alt_height;
    usbd_screen_alt_jpeg_cb_t alt_jpeg;
    void *alt_ctx;
} usbd_screen_config_t;

esp_err_t usbd_screen_start(const usbd_screen_config_t *cfg);

#ifdef __cplusplus
}
#endif
