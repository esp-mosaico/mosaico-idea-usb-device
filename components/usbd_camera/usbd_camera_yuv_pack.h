// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Compact UYVY rows in the SAME buffer, preserving [U,Y0,V,Y1] byte order.
 * The pinned S31 JPEG driver's YUV422 selector accepts this DMA layout;
 * permuting it to the selector's YVYU enum name corrupts luma/chroma.
 * Run only after the local preview has consumed UYVY. The caller exclusively
 * owns a writable borrowed frame, encodes the result, then returns the frame.
 * width must be positive/even; height positive; stride0 means width*2. The last
 * row's trailing padding need not be readable. All arithmetic/capacity/range
 * checks complete before pixel mutation. On failure, pixels are unchanged and
 * *packed_bytes is zero. packed_bytes must be separate from the frame storage.
 * This helper never allocates or touches sensor-JPEG passthrough frames. */
bool usbd_camera_compact_uyvy(uint8_t *buffer, size_t capacity, uint32_t width,
                                 uint32_t height, size_t stride, size_t *packed_bytes);
