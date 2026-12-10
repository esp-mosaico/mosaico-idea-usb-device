// SPDX-License-Identifier: Apache-2.0
// GSP adapter for the PORT UI core: one full-screen Canvas fed from the app's
// own RGB565 framebuffer, touch through the input interceptor, a 16 ms timer
// for ticks, the AI key and the Gateway pointer RPC. Everything that touches
// the UI runs on the GSP render task.
#pragma once

#include "esp_err.h"
#include "esp_gsp.h"

esp_err_t usbd_gsp_start(esp_gsp_handle_t ui);

/* Copies what the screen shows (the UI, or the PC frame in the live DISPLAY
 * view) into dst, 480x480 RGB565, at the next render tick. Call from any task
 * but the render task. */
esp_err_t usbd_gsp_snapshot(uint16_t *dst, uint32_t timeout_ms);
