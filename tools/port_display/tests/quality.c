// SPDX-License-Identifier: Apache-2.0
#include "../PortPixels.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef PORT_QUALITY_UNIFORM
static void uniform(const port_pixel_quantizer_t *q, uint16_t *dst, const uint8_t *src,
                    size_t stride, unsigned w, unsigned h, unsigned menu_height) {
    port_pixels_bgra565(q, dst, src, stride, w, h);
    port_pixels_menu_backdrop(q, dst, src, stride, w, h, menu_height);
}
#define port_pixels_convert uniform
#endif
static port_pixel_quantizer_t q;
static unsigned failures, checks;
static void check(int ok, const char *name) {
    ++checks;
    if (!ok && ++failures <= 3) fprintf(stderr, "FAIL %s\n", name);
}
static unsigned nearest(unsigned v, unsigned bits) {
    unsigned best = 0, error = 256;
    for (unsigned n = 0; n < (1U << bits); ++n) {
        int d = (int)port_expand_component(n, bits) - (int)v;
        unsigned e = (unsigned)(d < 0 ? -d : d);
        if (e < error) { error = e; best = n; }
    }
    return best;
}
static uint16_t nearest_pixel(const uint8_t *p) {
    return (uint16_t)(nearest(p[2], 5) << 11 | nearest(p[1], 6) << 5 | nearest(p[0], 5));
}
static unsigned expand(uint16_t p, unsigned c) {
    return port_expand_component(c == 2 ? p >> 11 : c == 1 ? (p >> 5) & 63 : p & 31, c == 1 ? 6 : 5);
}
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
int main(int argc, char **argv) {
    port_pixels_init(&q);
    for (unsigned v = 0; v < 256; ++v) {
        uint8_t src[8 * 48]; uint16_t out[66], ordered[64];
        memset(src, 0xA5, sizeof(src)); out[0] = out[65] = 0xBEEF;
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x)
            memset(src + y * 48 + x * 4, (int)v, 4);
        port_pixels_convert(&q, out + 1, src, 48, 8, 8, 0);
        port_pixels_bgra565(&q, ordered, src, 48, 8, 8);
        check(!memcmp(out + 1, ordered, sizeof(ordered)), "flat gradients retain the unbiased ordered dither");
        check(out[0] == 0xBEEF && out[65] == 0xBEEF, "adaptive output bounds");
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x)
            memset(src + y * 48 + x * 4, (int)(x & 1 ? v ^ 128 : v), 4);
        port_pixels_convert(&q, out + 1, src, 48, 8, 8, 0);
        int exact = 1;
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x)
            if (out[1 + y * 8 + x] != nearest_pixel(src + y * 48 + x * 4)) exact = 0;
        check(exact, "one-pixel text-like edges use nearest color without spatial blur");
    }
    enum { W = 480, H = 48, S = W * 4 + 16 };
    uint8_t src[H * S], expected[H * S]; uint16_t out[W * H], ref[W * H];
    memset(src, 0xA5, sizeof(src)); memset(expected, 0xA5, sizeof(expected));
    for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
        uint8_t *p = src + y * S + x * 4, *e = expected + y * S + x * 4;
        unsigned alpha = y > 4 && y < 20 && x % 16 < 6 ? (x * 37 + y * 13) % 256 : 0;
        for (unsigned c = 0; c < 3; ++c) {
            unsigned bg = (c == 0 ? 150 : c == 1 ? 90 : 30);
            p[c] = (uint8_t)(((y < 16 ? 0 : bg) * (255 - alpha) + 255 * alpha + 127) / 255);
            e[c] = (uint8_t)((bg * (255 - alpha) + 255 * alpha + 127) / 255);
        }
        p[3] = e[3] = 255;
    }
    port_pixels_convert(&q, out, src, S, W, H, 30);
    port_pixels_convert(&q, ref, expected, S, W, H, 0);
    unsigned background_errors = 0, edge_errors = 0;
    for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
        unsigned i = y * W + x;
        if ((x % 16 > 7 || y >= 22) && out[i] != ref[i]) ++background_errors;
        for (unsigned c = 0; c < 3; ++c) {
            int d = (int)expand(out[i], c) - (int)expand(ref[i], c);
            if (abs(d) > (c == 1 ? 5 : 9)) ++edge_errors;
        }
    }
    check(!background_errors, "composited menu and body have no quantization seam");
    check(!edge_errors, "menu antialiasing stays within one565 step of clean reference");
    port_pixels_convert(&q, ref, src, S, W, H, 30);
    check(!memcmp(out, ref, sizeof(ref)), "adaptive dither remains fixed between identical frames");
    for (unsigned y = 0; y < H; ++y) for (unsigned x = W * 4; x < S; ++x)
        if (src[y * S + x] != 0xA5) { check(0, "source padding"); break; }
    uint8_t one[4] = {80, 150, 210, 255}; uint16_t single;
    port_pixels_convert(&q, &single, one, 4, 1, 1, 0);
    check(single == (uint16_t)(q.five[0][210] << 11 | q.six[0][150] << 5 | q.five[0][80]), "single-pixel image has valid neighbors");
    if (argc == 4 && !strcmp(argv[1], "--convert")) {
        static uint8_t image[480 * 480 * 4]; static uint16_t frame[480 * 480];
        FILE *f = fopen(argv[2], "rb"); if (!f) return 2;
        if (fread(image, 1, sizeof(image), f) != sizeof(image)) return 3;
        fclose(f);
        for (unsigned path = 0; path < 2; ++path) {
            double start = now();
            for (unsigned repeat = 0; repeat < 120; ++repeat) {
                if (path) port_pixels_convert(&q, frame, image, 480 * 4, 480, 480, 39);
                else { port_pixels_bgra565(&q, frame, image, 480 * 4, 480, 480); port_pixels_menu_backdrop(&q, frame, image, 480 * 4, 480, 480, 39); }
            }
            printf("%s pipeline %.3f ms/frame\n", path ? "adaptive" : "uniform", (now()-start)*1000/120);
            char name[2048]; snprintf(name, sizeof(name), "%s-%s.rgb565", argv[3], path ? "after" : "before");
            f = fopen(name, "wb"); if (!f) return 2; fwrite(frame, sizeof(uint16_t), 480 * 480, f); fclose(f);
        }
    }
    printf("%u/%u adaptive quality checks pass\n", checks - failures, checks);
    return failures ? 1 : 0;
}
