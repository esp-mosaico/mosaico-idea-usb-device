// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t five[64][256], six[64][256];
    uint8_t nearest_five[256], nearest_six[256];
} port_pixel_quantizer_t;

static const uint8_t port_pixel_bayer[8][8] = {
    {0,48,12,60,3,51,15,63}, {32,16,44,28,35,19,47,31},
    {8,56,4,52,11,59,7,55}, {40,24,36,20,43,27,39,23},
    {2,50,14,62,1,49,13,61}, {34,18,46,30,33,17,45,29},
    {10,58,6,54,9,57,5,53}, {42,26,38,22,41,25,37,21},
};

static inline unsigned port_expand_component(unsigned q, unsigned bits)
{
    return bits == 5 ? (q << 3) | (q >> 2) : (q << 2) | (q >> 4);
}

static inline void port_pixels_init(port_pixel_quantizer_t *q)
{
    for (unsigned bits = 5; bits <= 6; ++bits) {
        unsigned max = (1U << bits) - 1;
        for (unsigned v = 0; v < 256; ++v) {
            unsigned lo = 0;
            while (lo < max && port_expand_component(lo + 1, bits) <= v)
                ++lo;
            unsigned lower = port_expand_component(lo, bits);
            unsigned span = lo < max ? port_expand_component(lo + 1, bits) - lower : 1;
            unsigned nearest = lo + (lo < max && 2U * (v - lower) > span);
            (bits == 5 ? q->nearest_five : q->nearest_six)[v] = (uint8_t)nearest;
            for (unsigned rank = 0; rank < 64; ++rank) {
                unsigned up = lo < max && 128U * (v - lower) > (2U * rank + 1U) * span;
                (bits == 5 ? q->five : q->six)[rank][v] = (uint8_t)(lo + up);
            }
        }
    }
}

static inline void port_pixels_bgra565(const port_pixel_quantizer_t *q, uint16_t *dst,
                                        const uint8_t *src, size_t stride, unsigned width, unsigned height)
{
    /* Spatial phase never depends on frame number: still pictures stay still.
     * The lookup uses actual expanded565 levels, preserving exact colors and
     * the average of each8x8 tile instead of biasing gradients downward. */
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t *p = src + (size_t)y * stride;
        for (unsigned x = 0; x < width; ++x, p += 4) {
            unsigned rank = port_pixel_bayer[y & 7][x & 7];
            *dst++ = (uint16_t)(q->five[rank][p[2]] << 11 | q->six[rank][p[1]] << 5 | q->five[rank][p[0]]);
        }
    }
}

/* Menu foreground is already flattened over WindowServer's black matte.
 * Recover that matte per row, then recompose its white/gray antialiasing over
 * a continuous desktop background. Saturated status icons are kept intact. */
typedef struct {
    float scale, offset, error;
    unsigned hits;
} port_menu_matte_t;

static inline float port_menu_clip(float value)
{
    return value < 0 ? 0 : value > 255 ? 255 : value;
}

static inline void port_menu_try_matte(port_menu_matte_t *best, float scale, float offset,
                                       const uint8_t *row, const float background[][3], unsigned w)
{
    if (scale < -.02f || scale > 1.5f || offset < -32 || offset > 255) return;
    if (scale != 0 && offset > 32) return;
    if (best->hits && scale - best->scale < .005f && best->scale - scale < .005f &&
        offset - best->offset < .5f && best->offset - offset < .5f) return;
    unsigned hits = 0;
    float error = 0;
    float best_score = best->hits - best->error / 48.f;
    for (unsigned x = 0; x < w; ++x) {
        float sum = 0;
        int match = 1;
        for (unsigned c = 0; c < 3; ++c) {
            float d = row[x * 4 + c] - port_menu_clip(scale * background[x][c] + offset);
            if (d < -4 || d > 4) match = 0;
            sum += d * d;
        }
        if (match) { ++hits; error += sum; }
        if (best->hits && (float)(hits + (w - 1U - x)) - error / 48.f < best_score - 1e-4f) return;
    }
    /* A tolerance-count alone can absorb faint glyph antialiasing into the
     * matte. Weight inliers by residual so exact blank pixels win that tie. */
    float score = hits - error / 48.f;
    if (score > best_score || (score == best_score && error < best->error))
        *best = (port_menu_matte_t){scale, offset, error, hits};
}

static inline port_menu_matte_t port_menu_find_matte(const uint8_t *row, const float background[][3], unsigned w)
{
    port_menu_matte_t best = {0};
    port_menu_try_matte(&best, 0, 0, row, background, w);
    port_menu_try_matte(&best, 1, 0, row, background, w);
    if (best.hits == w && best.error == 0.f) return best;
    /* A neutral desktop has no chroma from which to fit a scale. Its lower
     * neutral quantile supplies the background without selecting white text. */
    unsigned histogram[256] = {0}, neutral = 0;
    for (unsigned x = 0; x < w; ++x) {
        const uint8_t *p = row + x * 4;
        unsigned hi = p[0], lo = p[0];
        for (unsigned c = 1; c < 3; ++c) {
            if (p[c] > hi) hi = p[c];
            if (p[c] < lo) lo = p[c];
        }
        if (hi - lo <= 4) { ++histogram[(p[0] + p[1] + p[2]) / 3]; ++neutral; }
    }
    if (neutral) {
        unsigned total = 0;
        for (unsigned v = 0; v < 256; ++v) {
            total += histogram[v];
            if (total >= (neutral + 4) / 5) {
                port_menu_try_matte(&best, 0, (float)v, row, background, w);
                break;
            }
        }
    }
    if (best.hits == w && best.error == 0.f) return best;
    /* Deterministic distributed samples avoid depending on any blank menu
     * column. Paired samples also cover horizontal neutral gradients. */
    unsigned seeds = w < 32 ? w : 32;
    for (unsigned i = 0; i < seeds && !(best.hits == w && best.error == 0.f); ++i) {
        unsigned positions[2] = {(i * 149U + 17U) % w, (i * 149U + 17U + w / 2 + i * 13U) % w};
        for (unsigned count = 1; count <= 2; ++count) {
            float sb = 0, sp = 0, sbb = 0, sbp = 0;
            for (unsigned n = 0; n < count; ++n) for (unsigned c = 0; c < 3; ++c) {
                unsigned x = positions[n];
                float b = background[x][c], p = row[x * 4 + c];
                sb += b; sp += p; sbb += b * b; sbp += b * p;
            }
            float n = (float)(count * 3), variance = n * sbb - sb * sb;
            if (variance < 128) continue;
            float scale = (n * sbp - sb * sp) / variance;
            float offset = (sp - scale * sb) / n;
            port_menu_try_matte(&best, scale, offset, row, background, w);
        }
    }
    return best;
}

static inline int port_pixels_menu_compose(uint8_t *dst, size_t dst_stride,
                                           const uint8_t *src, size_t stride, unsigned w, unsigned h,
                                           unsigned menu_height)
{
    if (!w || w > 480 || !menu_height || menu_height >= h || menu_height > 64) return 0;
    unsigned dark_height = 0;
    for (; dark_height < menu_height; ++dark_height) {
        unsigned dark = 0;
        for (unsigned x = 0; x < w; ++x) {
            const uint8_t *p = src + (size_t)dark_height * stride + x * 4;
            dark += p[0] < 64 && p[1] < 64 && p[2] < 64;
        }
        if (dark * 2 <= w) break;
    }
    if (!dark_height) return 0;
    unsigned end = dark_height + 6 < menu_height ? dark_height + 6 : menu_height;
    for (unsigned y = 0; y < end; ++y)
        memcpy(dst + (size_t)y * dst_stride, src + (size_t)y * stride, w * 4);
    float gradient[480][3] = {{0}}, background[480][3];
    if (h - end >= 8) for (unsigned x = 0; x < w; ++x) for (unsigned c = 0; c < 3; ++c) {
        unsigned lo = x > 8 ? x - 8 : 0, hi = x + 9 < w ? x + 9 : w;
        int difference = 0;
        for (unsigned xx = lo; xx < hi; ++xx) for (unsigned y = 0; y < 4; ++y)
            difference += (int)src[(size_t)(end + 4 + y) * stride + xx * 4 + c] -
                          src[(size_t)(end + y) * stride + xx * 4 + c];
        gradient[x][c] = (float)difference / (float)((hi - lo) * 16);
    }
    for (unsigned y = 0; y < end; ++y) {
        for (unsigned x = 0; x < w; ++x) for (unsigned c = 0; c < 3; ++c)
            background[x][c] = port_menu_clip(src[(size_t)end * stride + x * 4 + c] +
                                            gradient[x][c] * ((float)y - end));
        const uint8_t *row = src + (size_t)y * stride;
        port_menu_matte_t matte = port_menu_find_matte(row, background, w);
        if (!matte.hits) continue;
        for (unsigned x = 0; x < w; ++x) {
            const uint8_t *p = row + x * 4;
            float old[3], direction[3], dot = 0, energy = 0;
            int is_background = 1;
            for (unsigned c = 0; c < 3; ++c) {
                old[c] = port_menu_clip(matte.scale * background[x][c] + matte.offset);
                direction[c] = 255 - old[c];
                float d = p[c] - old[c];
                if (d < -4 || d > 4) is_background = 0;
                dot += d * direction[c]; energy += direction[c] * direction[c];
            }
            float alpha = energy > 1 ? dot / energy : 0;
            if (alpha < 0 || is_background) alpha = 0;
            if (alpha > 1) alpha = 1;
            int neutral = 1;
            for (unsigned c = 0; c < 3; ++c) {
                float residual = p[c] - old[c] - alpha * direction[c];
                if (residual < -4 || residual > 4) neutral = 0;
            }
            if (!neutral) continue;
            for (unsigned c = 0; c < 3; ++c)
                dst[(size_t)y * dst_stride + x * 4 + c] =
                    (uint8_t)(background[x][c] + alpha * (255 - background[x][c]) + .5f);
        }
    }
    return (int)end;
}

/* Keep the ordered path available for matte regression and quality A/B tests. */
static inline int port_pixels_menu_backdrop(const port_pixel_quantizer_t *q, uint16_t *dst,
                                           const uint8_t *src, size_t stride, unsigned w, unsigned h,
                                           unsigned menu_height)
{
    static _Thread_local uint8_t menu[64 * 480 * 4];
    int end = port_pixels_menu_compose(menu, w * 4, src, stride, w, h, menu_height);
    if (end) port_pixels_bgra565(q, dst, menu, w * 4, w, (unsigned)end);
    return end;
}

static inline const uint8_t *port_pixels_row(const uint8_t *src, size_t stride,
                                            const uint8_t *menu, unsigned menu_rows,
                                            unsigned w, unsigned y)
{
    return y < menu_rows ? menu + (size_t)y * w * 4 : src + (size_t)y * stride;
}

static inline unsigned port_pixels_edge(const uint8_t *a, const uint8_t *b)
{
    unsigned edge = 0;
    for (unsigned c = 0; c < 3; ++c) {
        unsigned d = a[c] > b[c] ? a[c] - b[c] : b[c] - a[c];
        if (d > edge) edge = d;
    }
    return edge;
}

static inline void port_pixels_convert(const port_pixel_quantizer_t *q, uint16_t *dst,
                                        const uint8_t *src, size_t stride, unsigned w, unsigned h,
                                        unsigned menu_height)
{
    static _Thread_local uint8_t menu[64 * 480 * 4];
    unsigned end = menu_height ? (unsigned)port_pixels_menu_compose(menu, w * 4, src, stride, w, h, menu_height) : 0;
    for (unsigned y = 0; y < h; ++y) {
        const uint8_t *row = port_pixels_row(src, stride, menu, end, w, y);
        const uint8_t *above = port_pixels_row(src, stride, menu, end, w, y ? y - 1 : y);
        const uint8_t *below = port_pixels_row(src, stride, menu, end, w, y + 1 < h ? y + 1 : y);
        unsigned left_edge = 0;
        for (unsigned x = 0; x < w; ++x) {
            const uint8_t *p = row + x * 4;
            unsigned edge = left_edge;
            unsigned d = port_pixels_edge(p, above + x * 4);
            if (d > edge) edge = d;
            d = port_pixels_edge(p, below + x * 4);
            if (d > edge) edge = d;
            unsigned right_edge = (x + 1 < w) ? port_pixels_edge(p, p + 4) : 0;
            if (right_edge > edge) edge = right_edge;
            left_edge = right_edge;
            /* No averaging, sharpening halo or temporal noise: strong edges
             * use nearest expanded565 levels; smooth gradients retain dither.
             * Classify the composited menu, so its old matte cannot become
             * a new horizontal quantization seam. */
            if (edge >= 8) {
                *dst++ = (uint16_t)(q->nearest_five[p[2]] << 11 |
                                    q->nearest_six[p[1]] << 5 | q->nearest_five[p[0]]);
            } else {
                unsigned strength = edge <= 2 ? 64 : (8 - edge) * 64 / 6;
                int rank = port_pixel_bayer[y & 7][x & 7];
                rank = (64 * 64 + (2 * rank + 1 - 64) * (int)strength) / 128;
                *dst++ = (uint16_t)(q->five[rank][p[2]] << 11 |
                                    q->six[rank][p[1]] << 5 | q->five[rank][p[0]]);
            }
        }
    }
}
