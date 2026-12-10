// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FACTORY_CAMERA_WIDTH 448U
#define FACTORY_CAMERA_HEIGHT 320U

/* Produce a clockwise-270-degree, center-cropped RGB565 preview from UYVY.
 * The optional flip mirrors the displayed image horizontally. */
bool factory_camera_preview_convert(const uint8_t *source, size_t source_bytes,
                                    uint32_t width, uint32_t height, uint32_t stride,
                                    uint16_t *output, size_t output_pixels,
                                    uint32_t output_width, uint32_t output_height, bool flip);
