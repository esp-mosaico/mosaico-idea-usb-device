// SPDX-License-Identifier: Apache-2.0
#include "../PortPixels.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned failures, checks;
static int baseline;
static port_pixel_quantizer_t quantizer;
static void convert(uint16_t *dst, const uint8_t *src, size_t stride, unsigned w, unsigned h)
{
    if (!baseline) { port_pixels_bgra565(&quantizer, dst, src, stride, w, h); return; }
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            const uint8_t *p = src + y * stride + x * 4;
            *dst++ = (uint16_t)((p[2] & 248) << 8 | (p[1] & 252) << 3 | p[0] >> 3);
        }
}
static unsigned channel(uint16_t c, unsigned n)
{
    unsigned q = n == 0 ? c & 31 : n == 1 ? (c >> 5) & 63 : c >> 11;
    return port_expand_component(q, n == 1 ? 6 : 5);
}
static void check(int ok, const char *what)
{
    ++checks;
    if (!ok && ++failures <= 3) fprintf(stderr, "FAIL %s\n", what);
}
static double seconds(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
int main(int argc, char **argv)
{
    baseline = argc > 1 && !strcmp(argv[1], "--baseline");
    port_pixels_init(&quantizer);
    uint8_t src[8 * 48]; uint16_t dst[66], repeat[64];
    for (unsigned n = 0; n < 3; ++n) for (unsigned v = 0; v < 256; ++v) {
        memset(src, 0xA5, sizeof(src));
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x) {
            uint8_t *p = src + y * 48 + x * 4; memset(p, 0, 4); p[n] = v;
        }
        dst[0] = dst[65] = 0xBEEF; convert(dst + 1, src, 48, 8, 8);
        unsigned sum = 0, max_error = 0; int exact = 1, other = 1;
        for (unsigned i = 1; i <= 64; ++i) {
            unsigned c = channel(dst[i], n); sum += c;
            unsigned error = c > v ? c - v : v - c;
            if (error > max_error) max_error = error;
            if (c != v) exact = 0;
            for (unsigned k = 0; k < 3; ++k) if (k != n && channel(dst[i], k)) other = 0;
        }
        check(fabs(sum / 64.0 - v) <= .08, "tile mean must preserve gradient brightness");
        check(max_error <= (n == 1 ? 4U : 8U), "quantization stays within one565 step");
        check(other && dst[0] == 0xBEEF && dst[65] == 0xBEEF, "channel packing and output bounds");
        if (v == 0 || v == 255) check(exact, "black and white remain exact");
        convert(repeat, src, 48, 8, 8);
        check(!memcmp(repeat, dst + 1, sizeof(repeat)), "static image cannot flicker between frames");
        int padding = 1;
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 32; x < 48; ++x)
            if (src[y * 48 + x] != 0xA5) padding = 0;
        check(padding, "source row padding is untouched");
    }
    {
        enum { MW = 32, MH = 40, MS = MW * 4 + 16 };
        uint8_t image[MH * MS]; uint16_t old[MW * MH], fixed[MW * MH];
        memset(image, 0xA5, sizeof(image));
        for (unsigned y = 0; y < MH; ++y) for (unsigned x = 0; x < MW; ++x) {
            uint8_t *p = image + y * MS + x * 4;
            p[0] = y < 16 ? 0 : 150; p[1] = y < 16 ? 0 : 90; p[2] = y < 16 ? 0 : 30; p[3] = 255;
        }
        uint8_t *white = image + 8 * MS + 8 * 4;
        white[0] = white[1] = white[2] = 255;
        uint8_t *orange = image + 8 * MS + 12 * 4;
        orange[0] = 32; orange[1] = 96; orange[2] = 255;
        uint8_t *blue = image + 8 * MS + 16 * 4; blue[0] = 48;
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        int band = port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30);
        check(band >= 16 && band < 30 && fixed[0] != 0, "black menu backdrop is replaced without cropping");
        check(fixed[8 * MW + 8] == old[8 * MW + 8] && fixed[8 * MW + 12] == old[8 * MW + 12] &&
              fixed[8 * MW + 16] == old[8 * MW + 16], "menu text and colored status icons remain present and exact");
        check(!memcmp(fixed + 16 * MW, old + 16 * MW, (MH - 16) * MW * 2), "desktop below the menu remains pixel-exact");
        for (unsigned x = 0; x < MW; ++x) {
            uint8_t *p = image + 16 * MS + x * 4; p[0] = 120; p[1] = 72; p[2] = 24;
        }
        memcpy(image + 16 * MS + 8 * 4, white, 4);
        memcpy(image + 16 * MS + 12 * 4, orange, 4);
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30);
        check(channel(fixed[16 * MW], 0) >= 144 && channel(fixed[16 * MW], 1) >= 86,
              "colored one-pixel menu shadow is removed along with its black backdrop");
        check(fixed[16 * MW + 8] == old[16 * MW + 8] && fixed[16 * MW + 12] == old[16 * MW + 12],
              "text and icons on the shadow row are preserved");
        check(!memcmp(fixed + 17 * MW, old + 17 * MW, (MH - 17) * MW * 2),
              "shadow correction cannot change application pixels below the edge");
        /* The real menu has enough text to defeat a three-quarter row gate. */
        for (unsigned x = 0; x < 20; ++x)
            memcpy(image + 16 * MS + x * 4, x & 1 ? orange : white, 4);
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30);
        check(channel(fixed[16 * MW + 24], 0) >= 144 && channel(fixed[16 * MW + 24], 1) >= 86,
              "dense menu text must not hide the remaining background shadow");
        check(!memcmp(fixed + 16 * MW, old + 16 * MW, 20 * 2),
              "dense edge text and colored icons remain pixel-exact");
        for (unsigned x = 0; x < MW; ++x) {
            uint8_t *p = image + 17 * MS + x * 4; p[0] = 156; p[1] = 94; p[2] = 35;
            p = image + 18 * MS + x * 4; p[0] = 146; p[1] = 88; p[2] = 28;
        }
        memcpy(image + 17 * MS + 8 * 4, white, 4);
        memcpy(image + 18 * MS + 12 * 4, orange, 4);
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30);
        int fringe_exact = 1;
        for (unsigned y = 17; y < 19; ++y) for (unsigned x = 16; x < MW; ++x) {
            unsigned rank = port_pixel_bayer[y & 7][x & 7];
            uint16_t background = (uint16_t)(quantizer.five[rank][30] << 11 |
                                             quantizer.six[rank][90] << 5 | quantizer.five[rank][150]);
            if (fixed[y * MW + x] != background) fringe_exact = 0;
        }
        check(fringe_exact, "both light and dark capture-scaler fringes are removed");
        check(fixed[17 * MW + 8] == old[17 * MW + 8] && fixed[18 * MW + 12] == old[18 * MW + 12],
              "text and icons extending past the shadow are preserved");
        check(!memcmp(fixed + 19 * MW, old + 19 * MW, (MH - 19) * MW * 2),
              "pixels past the capture fringe remain exact");
        for (unsigned x = 1; x < MW; ++x) {
            uint8_t *p = image + 16 * MS + x * 4; p[0] = 150; p[1] = 90; p[2] = 30;
        }
        image[16 * MS] = 120; image[16 * MS + 1] = 72; image[16 * MS + 2] = 24;
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30);
        check(fixed[16 * MW] == old[16 * MW],
              "an isolated matching colored icon is not a full menu shadow");
        memcpy(fixed, old, sizeof(old));
        check(!port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 0) && !memcmp(fixed, old, sizeof(old)),
              "hidden menu never changes fullscreen application content");
        for (unsigned y = 0; y < 16; ++y) for (unsigned x = 0; x < MW; ++x) {
            uint8_t *p = image + y * MS + x * 4; p[0] = p[1] = p[2] = 255;
        }
        convert(old, image, MS, MW, MH); memcpy(fixed, old, sizeof(old));
        check(!port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 30) && !memcmp(fixed, old, sizeof(old)),
              "light menu theme remains unchanged");
    }
    {
        enum { MW = 480, MH = 48, MS = MW * 4 + 16 };
        uint8_t image[MH * MS], desired[MH * MS], mask[MW * MH];
        uint16_t original[MW * MH], expected[MW * MH], fixed[MW * MH];
        static const int scale[22] = {0,0,0,0,0,0,0,0,0,0,0,0,0,35,0,260,830,1040,995,1000,1000,1000};
        static const int offset[22] = {0,0,0,0,0,0,0,0,0,0,0,0,0,-2,0,-10,-3,-2,-1,0,0,0};
        for (unsigned palette = 0; palette < 3; ++palette) {
            memset(image, 0xA5, sizeof(image)); memset(desired, 0xA5, sizeof(desired));
            for (unsigned y = 0; y < MH; ++y) for (unsigned x = 0; x < MW; ++x) {
                unsigned bg[3] = {170 + x / 16 + y, 110 + x / 32 + y, 40 + x / 24 + y};
                if (palette == 1) { bg[0] = 150 + x / 96 + y; bg[1] = 170 + x / 128 + y; bg[2] = 190 + x / 96 + y; }
                if (palette == 2) bg[0] = bg[1] = bg[2] = 90 + x / 16 + y;
                unsigned alpha = y >= 5 && y <= 20 && x % 16 < 6 ? 32 + (x * 37 + y * 13) % 224 : 0;
                mask[y * MW + x] = alpha ? 1 : 0;
                for (unsigned c = 0; c < 3; ++c) {
                    int old = y < 22 ? ((int)bg[c] * scale[y] + 500) / 1000 + offset[y] : (int)bg[c];
                    if (old < 0) old = 0;
                    if (old > 255) old = 255;
                    image[y * MS + x * 4 + c] = (uint8_t)((old * (255 - alpha) + 255 * alpha + 127) / 255);
                    desired[y * MS + x * 4 + c] = (uint8_t)((bg[c] * (255 - alpha) + 255 * alpha + 127) / 255);
                }
                image[y * MS + x * 4 + 3] = desired[y * MS + x * 4 + 3] = 255;
            }
            static const uint8_t icons[3][4] = {{32,96,255,255},{48,0,0,255},{200,50,130,255}};
            for (unsigned i = 0; i < 3; ++i) {
                memcpy(image + 9 * MS + (17 + i) * 4, icons[i], 4);
                memcpy(desired + 9 * MS + (17 + i) * 4, icons[i], 4);
                mask[9 * MW + 17 + i] = 2;
            }
            convert(original, image, MS, MW, MH); convert(expected, desired, MS, MW, MH);
            memcpy(fixed, original, sizeof(fixed));
            int processed = port_pixels_menu_backdrop(&quantizer, fixed, image, MS, MW, MH, 32);
            unsigned background_errors = 0, antialias_errors = 0, max_error[3] = {0};
            for (unsigned y = 0; y < 22; ++y) for (unsigned x = 0; x < MW; ++x) {
                unsigned i = y * MW + x;
                if (!mask[i] && fixed[i] != expected[i]) ++background_errors;
                if (mask[i] != 1) continue;
                for (unsigned c = 0; c < 3; ++c) {
                    unsigned a = channel(fixed[i], c), b = channel(expected[i], c);
                    unsigned error = a > b ? a - b : b - a;
                    if (error > max_error[c]) max_error[c] = error;
                    unsigned shift = c == 0 ? 0 : c == 1 ? 5 : 11;
                    unsigned bits = c == 1 ? 63 : 31;
                    int codes = (int)((fixed[i] >> shift) & bits) - (int)((expected[i] >> shift) & bits);
                    if (codes < -1 || codes > 1) ++antialias_errors;
                }
            }
            check(processed > 0 && !background_errors, "full-width menu background continuity includes the bright left edge");
            check(!antialias_errors, "antialiased glyph edges are rematted instead of retaining a dark underline");
            check(!memcmp(fixed + 22 * MW, original + 22 * MW, (MH - 22) * MW * 2),
                  "desktop outside the menu matte remains pixel-exact");
            for (unsigned i = 0; i < 3; ++i)
                check(fixed[9 * MW + 17 + i] == original[9 * MW + 17 + i], "colored status icons stay exact during rematting");
            printf("matte palette%u: background_errors=%u, antialias_errors=%u, max_RGB565_error=%u/%u/%u\n",
                   palette, background_errors, antialias_errors, max_error[2], max_error[1], max_error[0]);
        }
    }
    uint8_t *gradient = malloc(480 * 480 * 4); uint16_t *frame = malloc(480 * 480 * 2);
    for (unsigned y = 0; y < 480; ++y) for (unsigned x = 0; x < 480; ++x) {
        uint8_t *p = gradient + (y * 480 + x) * 4;
        p[0] = p[1] = p[2] = (uint8_t)(x * 255 / 479); p[3] = 255;
    }
    double start = seconds();
    for (unsigned i = 0; i < 120; ++i) {
        void (*volatile fn)(uint16_t *,const uint8_t *,size_t,unsigned,unsigned) = convert;
        fn(frame, gradient, 480 * 4, 480, 480);
    }
    double ms = (seconds() - start) * 1000 / 120;
    if (argc > 2 && !strcmp(argv[1], "--dump")) {
        char path[2048]; snprintf(path, sizeof(path), "%s/display-gradient-after.rgb565", argv[2]);
        FILE *f = fopen(path, "wb"); if (!f) return 2; fwrite(frame, 2, 480 * 480, f); fclose(f);
        baseline = 1; convert(frame, gradient, 480 * 4, 480, 480);
        snprintf(path, sizeof(path), "%s/display-gradient-before.rgb565", argv[2]);
        f = fopen(path, "wb"); if (!f) return 2; fwrite(frame, 2, 480 * 480, f); fclose(f);
    }
    free(gradient); free(frame);
    printf("%u/%u checks pass;480x480 conversion %.3fms/frame\n", checks - failures, checks, ms);
    return failures ? 1 : 0;
}
