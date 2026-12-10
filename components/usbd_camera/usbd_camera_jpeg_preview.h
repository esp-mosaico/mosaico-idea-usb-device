// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USBD_CAMERA_JPEG_PREVIEW_WIDTH 480U
#define USBD_CAMERA_JPEG_PREVIEW_HEIGHT 360U
#define USBD_CAMERA_JPEG_PREVIEW_PIXELS ((size_t)USBD_CAMERA_JPEG_PREVIEW_WIDTH * USBD_CAMERA_JPEG_PREVIEW_HEIGHT)
#define USBD_CAMERA_JPEG_PREVIEW_BYTES (USBD_CAMERA_JPEG_PREVIEW_PIXELS * sizeof(uint16_t))
#define USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES (1024U * 1024U)
#define USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH 640U
#define USBD_CAMERA_JPEG_PREVIEW_VGA_HEIGHT 480U
#define USBD_CAMERA_JPEG_PREVIEW_VGA_PIXELS ((size_t)USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH * USBD_CAMERA_JPEG_PREVIEW_VGA_HEIGHT)
#define USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES (USBD_CAMERA_JPEG_PREVIEW_VGA_PIXELS * sizeof(uint16_t))
#define USBD_CAMERA_JPEG_PREVIEW_VGA_ALIGNMENT 128U

typedef struct usbd_camera_jpeg_preview usbd_camera_jpeg_preview_t;

/* Cheap, allocation-free SOF0/EOI and geometry guard for native JPEG passthrough.
 * Checks the same bounded input contract as decode, with no codec/context or
 * output buffer. Entropy correctness remains the JPEG decoder's responsibility. */
esp_err_t usbd_camera_jpeg_preview_validate(const uint8_t *jpeg, size_t jpeg_bytes,
                                           uint32_t source_width, uint32_t source_height);

/* One camera worker owns the context. Open allocates a 614400-byte, 128-byte-
 * aligned PSRAM VGA scratch plus the codec's work state; no 3MP RGB allocation. */
esp_err_t usbd_camera_jpeg_preview_open(usbd_camera_jpeg_preview_t **out_preview);

/* Decode a complete baseline 4:3 JPEG (640x480 through 2048x1536) to the exact
 * 480x360 little-endian RGB565 local preview. The JPEG remains unchanged.
 * Decode to VGA, center-crop x140..499 across all 480 rows, then rotate270.
 * source_width/height must match the actual SOF0 dimensions, not a UI size.
 * The caller owns stable input and non-overlapping, 16-byte-aligned output for
 * the whole call; output_pixels is its uint16_t capacity. PSRAM output is valid.
 * Apply a horizontal display-space mirror only when flip is true.
 * Publish output only after ESP_OK; decode errors leave output unchanged. */
esp_err_t usbd_camera_jpeg_preview_decode(usbd_camera_jpeg_preview_t *preview,
                                         const uint8_t *jpeg, size_t jpeg_bytes,
                                         uint32_t source_width, uint32_t source_height,
                                         uint16_t *output, size_t output_pixels, bool flip);

/* Last successfully decoded full VGA picture, before local crop/rotation/flip.
 * NULL until success. The context owns it; read/encode synchronously on the same
 * worker before its next decode/reset/close. Do not pass it to decode as output.
 * This allows a VGA compatibility encode without another full VGA allocation. */
const uint16_t *usbd_camera_jpeg_preview_vga(const usbd_camera_jpeg_preview_t *preview);

/* Discard codec history, e.g. after capture restart or a decoding failure.
 * On reset failure, decode returns ESP_ERR_INVALID_STATE until reset succeeds. */
esp_err_t usbd_camera_jpeg_preview_reset(usbd_camera_jpeg_preview_t *preview);
void usbd_camera_jpeg_preview_close(usbd_camera_jpeg_preview_t *preview);

#ifdef __cplusplus
}
#endif
