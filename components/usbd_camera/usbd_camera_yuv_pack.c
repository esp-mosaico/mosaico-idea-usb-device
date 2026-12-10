// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_yuv_pack.h"
#include <string.h>

bool usbd_camera_compact_uyvy(uint8_t *buffer, size_t capacity, uint32_t width,
                                 uint32_t height, size_t stride, size_t *packed_bytes)
{
    if (packed_bytes) *packed_bytes = 0;
    if (!buffer || !packed_bytes || !width || (width & 1U) || !height || (uint64_t)width * 2U > SIZE_MAX)
        return false;
    const size_t row_bytes = (size_t)width * 2U;
    if (!stride) stride = row_bytes;
    if (stride < row_bytes || height > SIZE_MAX / row_bytes ||
            height - 1U > (SIZE_MAX - row_bytes) / stride) return false;
    const size_t required = (size_t)(height - 1U) * stride + row_bytes;
    if (capacity < required || (uintptr_t)buffer > UINTPTR_MAX - required) return false;
    /* The S31 JPEG DMA input is U,Y0,V,Y1 despite the pinned driver's
     * YVYU-named selector. Preserve channels; only remove row padding. */
    if (stride != row_bytes) {
        for (uint32_t y = 1; y < height; ++y)
            memmove(buffer + (size_t)y * row_bytes, buffer + (size_t)y * stride, row_bytes);
    }
    *packed_bytes = row_bytes * height;
    return true;
}
