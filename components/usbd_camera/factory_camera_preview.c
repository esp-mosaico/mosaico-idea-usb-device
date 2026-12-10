// SPDX-License-Identifier: Apache-2.0
#include "factory_camera_preview.h"

static unsigned channel(int value)
{
    return value < 0 ? 0U : value > 255 ? 255U : (unsigned)value;
}

bool factory_camera_preview_convert(const uint8_t *source, size_t source_bytes,
                                    uint32_t width, uint32_t height, uint32_t stride,
                                    uint16_t *output, size_t output_pixels,
                                    uint32_t output_width, uint32_t output_height, bool flip)
{
    /* Bound both address arithmetic and the small row-offset scratch buffer.
     * No DMA engine receives a cropped or unaligned PSRAM address. */
    if (!source || !output || width < 2U || (width & 1U) || width > 4096U ||
            !height || height > 4096U || !output_width || output_width > 480U ||
            !output_height || output_height > 480U ||
            output_pixels < (size_t)output_width * output_height) {
        return false;
    }
    if (!stride) { stride = width * 2U; }
    if (stride < width * 2U || (stride & 1U) || height > source_bytes / stride) {
        return false;
    }
    uint32_t crop_height = height;
    uint32_t crop_width = height * output_height / output_width;
    if (crop_width > width) {
        crop_width = width;
        crop_height = width * output_width / output_height;
    }
    crop_width &= ~1U;
    if (!crop_width || !crop_height) { return false; }
    const uint32_t left = ((width - crop_width) / 2U) & ~1U;
    const uint32_t top = (height - crop_height) / 2U;
    size_t rows[480];
    for (uint32_t x = 0; x < output_width; ++x) {
        const uint32_t sample = flip ? output_width - 1U - x : x;
        rows[x] = (size_t)(top + sample * crop_height / output_width) * stride;
    }
    for (uint32_t y = 0; y < output_height; ++y) {
        const uint32_t sx = left + crop_width - 1U - y * crop_width / output_height;
        const size_t pair_offset = (size_t)(sx & ~1U) * 2U;
        uint16_t *dest = output + (size_t)y * output_width;
        for (uint32_t x = 0; x < output_width; ++x) {
            const uint8_t *pair = source + rows[x] + pair_offset;
            const int luma = (int)pair[(sx & 1U) ? 3 : 1] - 16;
            const int u = (int)pair[0] - 128, v = (int)pair[2] - 128;
            const int base = 298 * luma + 128;
            const unsigned r = channel((base + 409 * v) >> 8);
            const unsigned g = channel((base - 100 * u - 208 * v) >> 8);
            const unsigned b = channel((base + 516 * u) >> 8);
            dest[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
    return true;
}
