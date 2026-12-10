// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Exact factory preview samples, copied as contiguous UYVY source rows.
 * The consumer converts and transposes in place; no camera frame crosses tasks. */
size_t usbd_camera_preview_packet_size(uint32_t width, uint32_t height, uint32_t output_width,
                                      uint32_t output_height);
bool usbd_camera_preview_packet_copy(const uint8_t *source, size_t source_bytes,
                                     uint32_t width, uint32_t height, uint32_t stride,
                                     uint8_t *packet, size_t capacity, uint32_t output_width,
                                     uint32_t output_height, bool flip);
bool usbd_camera_preview_packet_decode(uint8_t *packet, size_t capacity,
                                       uint32_t width, uint32_t height,
                                       uint32_t output_width, uint32_t output_height);

/* The callback may only read source and write destination. False requests the
 * exact tiled fallback; source remains intact until the synchronous return. */
typedef bool (*usbd_camera_preview_transpose_fn)(const uint16_t *source, uint16_t *destination,
                                                uint32_t width, uint32_t height, void *context);
bool usbd_camera_preview_packet_decode_split(uint8_t *packet, size_t capacity,
                                             uint32_t width, uint32_t height,
                                             uint32_t output_width, uint32_t output_height,
                                             usbd_camera_preview_transpose_fn transpose, void *context);

/* Sample the unchanged logical factory stage before compact decoding. */
bool usbd_camera_preview_packet_sample(const uint8_t *packet, size_t capacity,
                                       uint32_t width, uint32_t height,
                                       uint32_t stage_width, uint32_t stage_height,
                                       uint32_t x, uint32_t y, uint16_t *pixel);

/* Decode only the pixels selected by the existing stage-to-display downsample.
 * Output is byte-identical to full decode followed by nearest-neighbor shrink.
 * False leaves the packet intact for the full-stage fallback. */
bool usbd_camera_preview_packet_decode_display(uint8_t *packet, size_t capacity,
                                               uint32_t width, uint32_t height,
                                               uint32_t stage_width, uint32_t stage_height,
                                               uint32_t display_width, uint32_t display_height);
