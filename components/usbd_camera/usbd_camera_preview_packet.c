// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_preview_packet.h"
#include <string.h>

typedef struct {
    uint32_t crop_width, crop_height, left, top;
    size_t pixels, raw_bytes, rgb_bytes, capacity;
} geometry_t;

static bool geometry(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, geometry_t *g)
{
    if (w < 2 || (w & 1) || w > 4096 || !h || h > 4096 || !ow || ow > 480 || !oh || oh > 480)
        return false;
    uint32_t ch = h, cw = h * oh / ow;
    if (cw > w) {
        cw = w;
        ch = w * ow / oh;
    }
    cw &= ~1U;
    if (!cw || !ch)
        return false;
    g->crop_width = cw;
    g->crop_height = ch;
    g->left = ((w - cw) / 2U) & ~1U;
    g->top = (h - ch) / 2U;
    g->pixels = (size_t)ow * oh;
    g->raw_bytes = (size_t)cw * 2U * ow;
    g->rgb_bytes = g->pixels * sizeof(uint16_t);
    size_t workspace = g->rgb_bytes * 2U;
    g->capacity = g->raw_bytes > workspace ? g->raw_bytes : workspace;
    g->capacity = (g->capacity + 127U) & ~(size_t)127U;
    return true;
}

size_t usbd_camera_preview_packet_size(uint32_t w, uint32_t h, uint32_t ow, uint32_t oh)
{
    geometry_t g;
    return geometry(w, h, ow, oh, &g) ? g.capacity : 0;
}

bool usbd_camera_preview_packet_copy(const uint8_t *source, size_t source_bytes,
                                     uint32_t w, uint32_t h, uint32_t stride,
                                     uint8_t *packet, size_t capacity, uint32_t ow, uint32_t oh, bool flip)
{
    geometry_t g;
    if (!source || !packet || !geometry(w, h, ow, oh, &g) || capacity < g.capacity)
        return false;
    if (!stride)
        stride = w * 2U;
    if (stride < w * 2U || (stride & 1U) || h > source_bytes / stride)
        return false;
    uintptr_t src = (uintptr_t)source, dst = (uintptr_t)packet;
    if (src > UINTPTR_MAX - source_bytes || dst > UINTPTR_MAX - capacity ||
        (src < dst + capacity && dst < src + source_bytes))
        return false;
    const size_t row_bytes = (size_t)g.crop_width * 2U;
    for (uint32_t x = 0; x < ow; ++x) {
        uint32_t sample = flip ? ow - 1U - x : x;
        size_t row = (size_t)(g.top + sample * g.crop_height / ow) * stride;
        memcpy(packet + (size_t)x * row_bytes, source + row + g.left * 2U, row_bytes);
    }
    return true;
}

static unsigned channel(int value)
{
    return value < 0 ? 0U : value > 255 ? 255U : (unsigned)value;
}

static uint16_t rgb565(const uint8_t *pair, uint32_t sx)
{
    /* The same BT.601 integer arithmetic as factory_camera_preview_convert. */
    int luma = (int)pair[(sx & 1U) ? 3 : 1] - 16;
    int u = (int)pair[0] - 128, v = (int)pair[2] - 128;
    int base = 298 * luma + 128;
    unsigned r = channel((base + 409 * v) >> 8);
    unsigned g = channel((base - 100 * u - 208 * v) >> 8);
    unsigned b = channel((base + 516 * u) >> 8);
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

bool usbd_camera_preview_packet_sample(const uint8_t *packet, size_t capacity,
                                       uint32_t w, uint32_t h, uint32_t sw, uint32_t sh,
                                       uint32_t x, uint32_t y, uint16_t *pixel)
{
    geometry_t g;
    if (!packet || !pixel || !geometry(w, h, sw, sh, &g) || capacity < g.capacity || x >= sw || y >= sh)
        return false;
    uint32_t sx = g.crop_width - 1U - y * g.crop_width / sh;
    const uint8_t *row = packet + (size_t)x * g.crop_width * 2U;
    *pixel = rgb565(row + (size_t)(sx & ~1U) * 2U, sx);
    return true;
}

bool usbd_camera_preview_packet_decode_display(uint8_t *packet, size_t capacity,
                                               uint32_t w, uint32_t h, uint32_t sw, uint32_t sh,
                                               uint32_t dw, uint32_t dh)
{
    geometry_t g;
    if (!packet || ((uintptr_t)packet % _Alignof(uint16_t)) ||
        !geometry(w, h, sw, sh, &g) || capacity < g.capacity || !dw || dw > sw || !dh || dh > sh)
        return false;
    size_t bytes = (size_t)dw * dh * sizeof(uint16_t);
    /* Keep all source rows intact until conversion completes. Unusual large
     * sensor geometries may not have this disjoint scratch: use the old path. */
    size_t offset = g.capacity - bytes;
    if (offset < g.raw_bytes || offset < bytes)
        return false;
    uint16_t *columns = (uint16_t *)(packet + offset);
    uint16_t offsets[480];
    for (uint32_t y = 0; y < dh; ++y) {
        uint32_t logical_y = y * sh / dh;
        offsets[y] = (uint16_t)(g.crop_width - 1U - logical_y * g.crop_width / sh);
    }
    for (uint32_t x = 0; x < dw; ++x) {
        uint32_t logical_x = x * sw / dw;
        const uint8_t *row = packet + (size_t)logical_x * g.crop_width * 2U;
        for (uint32_t y = 0; y < dh; ++y) {
            uint32_t sx = offsets[y];
            columns[(size_t)x * dh + y] = rgb565(row + (size_t)(sx & ~1U) * 2U, sx);
        }
    }
    uint16_t *output = (uint16_t *)packet;
    for (uint32_t by = 0; by < dh; by += 16U)
        for (uint32_t bx = 0; bx < dw; bx += 16U)
            for (uint32_t y = by; y < dh && y < by + 16U; ++y)
                for (uint32_t x = bx; x < dw && x < bx + 16U; ++x)
                    output[(size_t)y * dw + x] = columns[(size_t)x * dh + y];
    return true;
}

bool usbd_camera_preview_packet_decode(uint8_t *packet, size_t capacity,
                                       uint32_t w, uint32_t h, uint32_t ow, uint32_t oh)
{
    geometry_t g;
    if (!packet || ((uintptr_t)packet % _Alignof(uint16_t)) ||
        !geometry(w, h, ow, oh, &g) || capacity < g.capacity)
        return false;
    uint16_t column[480];
    uint16_t *pixels = (uint16_t *)packet;
    /* Shrink forward, expand backward. A temporary column preserves source
     * bytes before replacing them, including upscaled factory test geometries. */
    for (uint32_t step = 0; step < ow; ++step) {
        uint32_t x = oh <= g.crop_width ? step : ow - 1U - step;
        const uint8_t *row = packet + (size_t)x * g.crop_width * 2U;
        for (uint32_t y = 0; y < oh; ++y) {
            uint32_t sx = g.crop_width - 1U - y * g.crop_width / oh;
            column[y] = rgb565(row + (size_t)(sx & ~1U) * 2U, sx);
        }
        memcpy(pixels + (size_t)x * oh, column, (size_t)oh * sizeof(uint16_t));
    }
    /* Transpose column-major RGB into the factory's row-major image in place.
     * The visited bitmap occupies source bytes released by the conversion. */
    uint8_t *visited = packet + g.rgb_bytes;
    memset(visited, 0, (g.pixels + 7U) / 8U);
    for (size_t start = 0; start < g.pixels; ++start) {
        if (visited[start >> 3] & (1U << (start & 7U)))
            continue;
        size_t at = start;
        uint16_t carry = pixels[at];
        do {
            size_t next = (at % oh) * ow + at / oh;
            uint16_t displaced = pixels[next];
            pixels[next] = carry;
            carry = displaced;
            visited[at >> 3] |= (uint8_t)(1U << (at & 7U));
            at = next;
        } while (at != start);
    }
    return true;
}

bool usbd_camera_preview_packet_decode_split(uint8_t *packet, size_t capacity,
                                             uint32_t w, uint32_t h, uint32_t ow, uint32_t oh,
                                             usbd_camera_preview_transpose_fn transpose, void *context)
{
    geometry_t g;
    if (!packet || ((uintptr_t)packet % _Alignof(uint16_t)) ||
        !geometry(w, h, ow, oh, &g) || capacity < g.capacity)
        return false;
    uint16_t column[480], offsets[480];
    for (uint32_t y = 0; y < oh; ++y)
        offsets[y] = (uint16_t)(g.crop_width - 1U - y * g.crop_width / oh);
    uint16_t *columns = (uint16_t *)(packet + g.capacity - g.rgb_bytes);
    /* Convert backward into the upper workspace. Every destination starts at
     * or above its source row, and that row is fully sampled before its write.
     * The lower RGB plane is disjoint from all converted columns. */
    for (uint32_t x = ow; x-- > 0;) {
        const uint8_t *row = packet + (size_t)x * g.crop_width * 2U;
        for (uint32_t y = 0; y < oh; ++y) {
            uint32_t sx = offsets[y];
            column[y] = rgb565(row + (size_t)(sx & ~1U) * 2U, sx);
        }
        memcpy(columns + (size_t)x * oh, column, (size_t)oh * sizeof(uint16_t));
    }
    uint16_t *output = (uint16_t *)packet;
    if (transpose && transpose(columns, output, ow, oh, context))
        return true;
    /* Small tiles keep both strides resident in the shared L1 cache. */
    for (uint32_t by = 0; by < oh; by += 16U)
        for (uint32_t bx = 0; bx < ow; bx += 16U)
            for (uint32_t y = by; y < oh && y < by + 16U; ++y)
                for (uint32_t x = bx; x < ow && x < bx + 16U; ++x)
                    output[(size_t)y * ow + x] = columns[(size_t)x * oh + y];
    return true;
}
