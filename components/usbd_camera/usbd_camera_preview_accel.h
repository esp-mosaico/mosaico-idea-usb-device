// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Single preview-worker ownership. No sensor/MMAP frame reaches this module. */
bool usbd_camera_preview_accel_transpose(const uint16_t *source, uint16_t *destination,
                                         uint32_t width, uint32_t height, void *verify);
esp_err_t usbd_camera_preview_accel_close(void);
void usbd_camera_preview_accel_diagnostics(unsigned result[3]);
