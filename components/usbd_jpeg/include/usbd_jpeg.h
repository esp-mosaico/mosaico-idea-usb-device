// SPDX-License-Identifier: Apache-2.0
// The chip's one hardware JPEG encoder, shared by Iris screenshots and the
// CAMERA streams. Calls are serialized; each blocks until its picture is done.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t usbd_jpeg_init(void);

/* Buffers the encoder can read (raw pictures) or write (JPEG). The pinned IDF
 * allocator uses aligned PSRAM (unencrypted PSRAM when configured), with no
 * internal-RAM fallback. Both address and allocation size satisfy cache/DMA. */
void *usbd_jpeg_alloc(size_t size, bool output, size_t *allocated);

/* Little-endian RGB565, w x h, no padding. full_chroma keeps text edges clean
 * (4:4:4); otherwise 4:2:2. Use a distinct output allocation from usbd_jpeg_alloc
 * with cap >= 1024. quality is 1..100; size is zero on failure. Input remains
 * stable until return; the driver writes it back to memory before DMA. */
esp_err_t usbd_jpeg_encode_rgb565(const uint16_t *px, int w, int h, int quality, bool full_chroma,
                                  uint8_t *out, size_t cap, size_t *size);

/* Tight packed UYVY (U,Y0,V,Y1), w even, w*h*2 source bytes. The pinned S31
 * driver's YUV422 enum is named YVYU, but its DMA input layout is UYVY.
 * source_bytes is the
 * actual readable input capacity after row packing. Uses the same encoder lock
 * and output/quality/lifetime contract as RGB565; output JPEG sampling is 4:2:2. */
esp_err_t usbd_jpeg_encode_yuv422(const uint8_t *uyvy, size_t source_bytes, int w, int h,
                                  int quality, uint8_t *out, size_t cap, size_t *size);

#ifdef __cplusplus
}
#endif
