// SPDX-License-Identifier: Apache-2.0
#include "usbd_icons.h"

#include <stddef.h>
#include <string.h>

#include "usbd_icons_data.h"

/* The largest asset is a 128px instrument. Two source scanlines are enough
 * for bilinear sampling, keeping transient stack use bounded to 256 bytes. */
#define MAX_ICON_WIDTH 128

static const usbd_icon_asset_t *find_asset(const char *name)
{
    if (!name) {
        return NULL;
    }
    if (strcmp(name, "undoKey") == 0)
        name = "undo";
    else if (strcmp(name, "wifi") == 0)
        name = "network";
    else if (strcmp(name, "globe") == 0)
        name = "language";
    else if (strcmp(name, "backspace") == 0)
        name = "erase";
    for (unsigned i = 0; i < usbd_icon_asset_count; i++) {
        if (strcmp(name, usbd_icon_assets[i].name) == 0) {
            return &usbd_icon_assets[i];
        }
    }
    return NULL;
}

static void decode_row(const usbd_icon_asset_t *asset, unsigned y, uint8_t *out)
{
    const uint8_t *p = asset->rle + asset->rows[y];
    const uint8_t *end = asset->rle + asset->rows[y + 1];
    unsigned x = 0;
    while (p < end) {
        unsigned length = *p++;
        uint8_t value = *p++;
        memset(out + x, value, length);
        x += length;
    }
}

static inline unsigned div255(unsigned x)
{
    unsigned t = x + 128U;
    return (t + (t >> 8)) >> 8;
}

static void blend_pixel(uint16_t *dst, uint32_t rgb, unsigned alpha)
{
    if (!alpha)
        return;
    if (alpha == 255) {
        *dst = (uint16_t)(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
        return;
    }
    unsigned p = *dst, r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    unsigned inv = 255 - alpha;
    r = div255(r * inv + ((rgb >> 16) & 255) * alpha);
    g = div255(g * inv + ((rgb >> 8) & 255) * alpha);
    b = div255(b * inv + (rgb & 255) * alpha);
    *dst = (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

static void draw_mask(pg_t *g, const usbd_icon_asset_t *asset, int x, int y, int size, uint32_t rgb, unsigned opacity)
{
    if (!g || !asset || size <= 0 || asset->width > MAX_ICON_WIDTH)
        return;
    prect_t clip = prect_intersect(g->clip, prect(x, y, size, size));
    if (prect_empty(clip))
        return;
    uint8_t first[MAX_ICON_WIDTH], second[MAX_ICON_WIDTH];
    int prev0 = -1, prev1 = -1;
    for (int yy = clip.y; yy < clip.y + clip.h; yy++) {
        int sy = ((2 * (yy - y) + 1) * asset->height * 128) / size - 128;
        sy = sy < 0 ? 0 : sy;
        int max_y = (asset->height - 1) * 256;
        sy = sy > max_y ? max_y : sy;
        int row = sy >> 8, fy = sy & 255;
        int row2 = row + 1 < asset->height ? row + 1 : row;
        if (row != prev0) {
            if (row == prev1) {
                memcpy(first, second, asset->width);
            } else {
                decode_row(asset, (unsigned)row, first);
            }
            prev0 = row;
        }
        if (row2 != prev1) {
            if (row2 == prev0) {
                memcpy(second, first, asset->width);
            } else {
                decode_row(asset, (unsigned)row2, second);
            }
            prev1 = row2;
        }
        uint16_t *dst = g->px + (size_t)yy * g->stride;
        for (int xx = clip.x; xx < clip.x + clip.w; xx++) {
            int sx = ((2 * (xx - x) + 1) * asset->width * 128) / size - 128;
            sx = sx < 0 ? 0 : sx;
            int max_x = (asset->width - 1) * 256;
            sx = sx > max_x ? max_x : sx;
            int col = sx >> 8, fx = sx & 255;
            int next = col + 1 < asset->width ? col + 1 : col;
            unsigned a = first[col] * (256 - fx) + first[next] * fx;
            unsigned b = second[col] * (256 - fx) + second[next] * fx;
            unsigned cov = (a * (256 - fy) + b * fy + 32768) >> 16;
            if (cov) {
                blend_pixel(dst + xx, rgb, opacity == 255 ? cov : div255(cov * opacity));
            }
        }
    }
}

static void storage_icon(pg_t *g, int x, int y, int size, uint32_t foreground, uint32_t accent)
{
    if (!g || size <= 0)
        return;
    float s = (float)size, stroke = size > 40 ? s / 30 : 1.4f;
    pg_rrect(g, x + s * .20f, y + s * .29f, s * .60f, s * .63f, s * .12f, 0, OPQ(foreground), stroke);
    pg_rrect(g, x + s * .34f, y + s * .07f, s * .32f, s * .25f, s * .035f, 0, OPQ(foreground), stroke);
    pg_capsule(g, x + s * .43f, y + s * .15f, x + s * .43f, y + s * .21f, stroke * .5f, OPQ(accent));
    pg_capsule(g, x + s * .57f, y + s * .15f, x + s * .57f, y + s * .21f, stroke * .5f, OPQ(accent));
    pg_capsule(g, x + s * .33f, y + s * .77f, x + s * .49f, y + s * .77f, stroke * .5f, OPQ(accent));
    pg_circle(g, x + s * .66f, y + s * .77f, s * .027f, OPQ(accent));
}

void usbd_icon(pg_t *g, const char *name, int x, int y, int size, uint32_t rgb)
{
    if (name && strcmp(name, "storage") == 0) {
        storage_icon(g, x, y, size, rgb, rgb);
        return;
    }
    const usbd_icon_asset_t *asset = find_asset(name);
    if (!asset)
        asset = find_asset("info");
    draw_mask(g, asset, x, y, size, rgb, 255);
}

void usbd_instrument(pg_t *g, int mode, int x, int y, int size, uint32_t foreground, uint32_t accent, uint32_t phase_ms)
{
    if (mode == 5) {
        storage_icon(g, x, y, size, foreground, accent);
        return;
    }
    static const char *const base[] = {"instrument-display-base", "instrument-audio-base", "instrument-camera-base",
                                       "instrument-input-base", "instrument-network-base"};
    static const char *const color[] = {"instrument-display-accent", "instrument-audio-accent",
                                        "instrument-camera-accent", "instrument-input-accent",
                                        "instrument-network-accent"};
    if ((unsigned)mode >= sizeof(base) / sizeof(base[0]))
        return;
    draw_mask(g, find_asset(base[mode]), x, y, size, foreground, 255);
    unsigned alpha = 255;
    if (phase_ms) {
        unsigned phase = phase_ms % 1600;
        alpha = 192 + (phase <= 800 ? phase : 1600 - phase) * 63 / 800;
    }
    draw_mask(g, find_asset(color[mode]), x, y, size, accent, alpha);
}
