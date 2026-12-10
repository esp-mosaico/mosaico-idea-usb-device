// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_jpeg_preview.h"

#include <inttypes.h>
#include <limits.h>
#include <stdatomic.h>
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"

struct usbd_camera_jpeg_preview {
    jpeg_dec_handle_t decoder;
    uint16_t *vga;
    bool vga_valid, error_reported, success_reported;
};

static const char *TAG = "usbd_jpeg_preview";
static atomic_flag scratch_failure_reported = ATOMIC_FLAG_INIT;

_Static_assert(USBD_CAMERA_JPEG_PREVIEW_WIDTH == USBD_CAMERA_JPEG_PREVIEW_VGA_HEIGHT,
               "Quarter-turn output width is the full VGA height");
_Static_assert(USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH >= USBD_CAMERA_JPEG_PREVIEW_HEIGHT &&
               (USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH - USBD_CAMERA_JPEG_PREVIEW_HEIGHT) % 2U == 0U,
               "Center crop has an integer horizontal offset");

static esp_err_t report_error(usbd_camera_jpeg_preview_t *preview, const char *stage,
                              esp_err_t error, jpeg_error_t codec, uint32_t width,
                              uint32_t height, size_t bytes,
                              const jpeg_dec_header_info_t *info, int required, int actual)
{
    if (!preview->error_reported) {
        preview->error_reported = true;
        ESP_LOGW(TAG, "%s failed: err=0x%x codec=%d source=%" PRIu32 "x%" PRIu32
                      " bytes=%u returned=%ux%u required=%d written=%d; expected decode=640x480/614400 RGB565, local=center360x480/rotate270 ->480x360",
                 stage, (unsigned)error, (int)codec, width, height, (unsigned)bytes,
                 info ? (unsigned)info->width : 0U, info ? (unsigned)info->height : 0U,
                 required, actual);
    }
    return error;
}

static esp_err_t codec_error(jpeg_error_t error)
{
    switch (error) {
    case JPEG_ERR_OK: return ESP_OK;
    case JPEG_ERR_NO_MEM: return ESP_ERR_NO_MEM;
    case JPEG_ERR_INVALID_PARAM: return ESP_ERR_INVALID_ARG;
    case JPEG_ERR_NO_MORE_DATA: return ESP_ERR_INVALID_SIZE;
    case JPEG_ERR_UNSUPPORT_FMT:
    case JPEG_ERR_UNSUPPORT_STD: return ESP_ERR_NOT_SUPPORTED;
    default: return ESP_ERR_INVALID_RESPONSE;
    }
}

static esp_err_t create_decoder(usbd_camera_jpeg_preview_t *preview)
{
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    config.scale = (jpeg_resolution_t) {.width = 640, .height = 480};
    return codec_error(jpeg_dec_open(&config, &preview->decoder));
}

esp_err_t usbd_camera_jpeg_preview_open(usbd_camera_jpeg_preview_t **out_preview)
{
    if (!out_preview) return ESP_ERR_INVALID_ARG;
    *out_preview = NULL;
    usbd_camera_jpeg_preview_t *preview = heap_caps_calloc(1, sizeof(*preview), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!preview) return ESP_ERR_NO_MEM;
    preview->vga = heap_caps_aligned_alloc(USBD_CAMERA_JPEG_PREVIEW_VGA_ALIGNMENT, USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!preview->vga) {
        if (!atomic_flag_test_and_set_explicit(&scratch_failure_reported, memory_order_relaxed))
            ESP_LOGW(TAG, "cannot allocate %u-byte PSRAM VGA preview scratch", (unsigned)USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES);
        heap_caps_free(preview);
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t error = create_decoder(preview);
    if (error != ESP_OK) {
        if (preview->decoder) jpeg_dec_close(preview->decoder);
        heap_caps_free(preview->vga);
        heap_caps_free(preview);
        return error;
    }
    if (!preview->decoder) {
        heap_caps_free(preview->vga);
        heap_caps_free(preview);
        return ESP_ERR_INVALID_RESPONSE;
    }
    *out_preview = preview;
    return ESP_OK;
}

static unsigned big_endian_16(const uint8_t *p)
{
    return ((unsigned)p[0] << 8) | p[1];
}

/* Bound every marker read before handing untrusted capture lengths to the
 * prebuilt codec. Entropy validity itself remains the decoder's responsibility.
 * Sensor JPEGs use one interleaved baseline scan; progressive/multi-scan input
 * is deliberately rejected, and no input bytes are changed or synthesized. */
static esp_err_t check_jpeg(const uint8_t *jpeg, size_t bytes, uint32_t width, uint32_t height)
{
    if (bytes < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) return ESP_ERR_INVALID_RESPONSE;
    bool frame_seen = false;
    size_t at = 2;
    while (at < bytes) {
        if (jpeg[at++] != 0xff) return ESP_ERR_INVALID_RESPONSE;
        while (at < bytes && jpeg[at] == 0xff) ++at;
        if (at == bytes) return ESP_ERR_INVALID_SIZE;
        const unsigned marker = jpeg[at++];
        if (marker == 0 || marker == 0xd8 || marker == 0xd9 ||
                marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) return ESP_ERR_INVALID_RESPONSE;
        if (bytes - at < 2) return ESP_ERR_INVALID_SIZE;
        const size_t length = big_endian_16(jpeg + at);
        if (length < 2) return ESP_ERR_INVALID_RESPONSE;
        if (length > bytes - at) return ESP_ERR_INVALID_SIZE;
        const uint8_t *segment = jpeg + at + 2;
        const size_t payload = length - 2;
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            if (marker != 0xc0) return ESP_ERR_NOT_SUPPORTED;
            if (frame_seen || payload != 15 || segment[0] != 8 || segment[5] != 3)
                return ESP_ERR_NOT_SUPPORTED;
            if (big_endian_16(segment + 1) != height || big_endian_16(segment + 3) != width)
                return ESP_ERR_INVALID_SIZE;
            frame_seen = true;
        }
        at += length;
        if (marker != 0xda) continue;
        if (!frame_seen || payload != 10 || segment[0] != 3 ||
                segment[7] != 0 || segment[8] != 63 || segment[9] != 0) return ESP_ERR_NOT_SUPPORTED;
        while (at < bytes) {
            if (jpeg[at++] != 0xff) continue;
            while (at < bytes && jpeg[at] == 0xff) ++at;
            if (at == bytes) return ESP_ERR_INVALID_SIZE;
            const unsigned code = jpeg[at++];
            if (code == 0 || (code >= 0xd0 && code <= 0xd7)) continue;
            if (code == 0xd9) return at == bytes ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
            return ESP_ERR_NOT_SUPPORTED;
        }
        return ESP_ERR_INVALID_SIZE;
    }
    return ESP_ERR_INVALID_SIZE;
}

esp_err_t usbd_camera_jpeg_preview_validate(const uint8_t *jpeg, size_t bytes,
                                           uint32_t width, uint32_t height)
{
    if (!jpeg) return ESP_ERR_INVALID_ARG;
    if (!bytes || bytes > USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES || bytes > INT_MAX)
        return ESP_ERR_INVALID_SIZE;
    if ((uintptr_t)jpeg > UINTPTR_MAX - bytes) return ESP_ERR_INVALID_ARG;
    if (width < 640 || width > 2048 || height < 480 || height > 1536 ||
            (width & 7U) || (height & 7U) || width * 3U != height * 4U)
        return ESP_ERR_NOT_SUPPORTED;
    return check_jpeg(jpeg, bytes, width, height);
}

static bool buffers_overlap(const void *input, size_t input_bytes, const void *output, size_t output_bytes)
{
    const uintptr_t input_at = (uintptr_t)input, output_at = (uintptr_t)output;
    if (input_at > UINTPTR_MAX - input_bytes || output_at > UINTPTR_MAX - output_bytes) return true;
    return input_at < output_at + output_bytes && output_at < input_at + input_bytes;
}

esp_err_t usbd_camera_jpeg_preview_decode(usbd_camera_jpeg_preview_t *preview,
                                         const uint8_t *jpeg, size_t bytes,
                                         uint32_t width, uint32_t height,
                                         uint16_t *output, size_t output_pixels, bool flip)
{
    if (!preview) return ESP_ERR_INVALID_ARG;
    preview->vga_valid = false;
    if (!jpeg || !output) return ESP_ERR_INVALID_ARG;
    if (!preview->decoder || !preview->vga) return ESP_ERR_INVALID_STATE;
    if (!bytes || bytes > USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES || bytes > INT_MAX ||
            output_pixels < USBD_CAMERA_JPEG_PREVIEW_PIXELS) return ESP_ERR_INVALID_SIZE;
    if (((uintptr_t)output & 15U) ||
            buffers_overlap(jpeg, bytes, output, USBD_CAMERA_JPEG_PREVIEW_BYTES) ||
            buffers_overlap(jpeg, bytes, preview->vga, USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES) ||
            buffers_overlap(output, USBD_CAMERA_JPEG_PREVIEW_BYTES, preview->vga, USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES))
        return ESP_ERR_INVALID_ARG;
    esp_err_t error = usbd_camera_jpeg_preview_validate(jpeg, bytes, width, height);
    if (error != ESP_OK)
        return report_error(preview, "JPEG markers/SOF0", error, JPEG_ERR_OK, width, height, bytes, NULL, 0, 0);

    jpeg_dec_io_t io = {.inbuf = (uint8_t *)jpeg, .inbuf_len = (int)bytes};
    jpeg_dec_header_info_t decoded = {0};
    jpeg_error_t codec = jpeg_dec_parse_header(preview->decoder, &io, &decoded);
    error = codec_error(codec);
    if (error != ESP_OK)
        return report_error(preview, "decode header", error, codec, width, height, bytes, &decoded, 0, io.out_size);
    if (decoded.width != USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH || decoded.height != USBD_CAMERA_JPEG_PREVIEW_VGA_HEIGHT)
        return report_error(preview, "transformed dimensions", ESP_ERR_INVALID_SIZE, codec, width, height, bytes, &decoded, 0, io.out_size);
    int required = 0;
    codec = jpeg_dec_get_outbuf_len(preview->decoder, &required);
    error = codec_error(codec);
    if (error != ESP_OK)
        return report_error(preview, "output query", error, codec, width, height, bytes, &decoded, required, io.out_size);
    if (required != (int)USBD_CAMERA_JPEG_PREVIEW_VGA_BYTES)
        return report_error(preview, "output capacity", ESP_ERR_INVALID_SIZE, codec, width, height, bytes, &decoded, required, io.out_size);

    io.outbuf = (uint8_t *)preview->vga;
    codec = jpeg_dec_process(preview->decoder, &io);
    error = codec_error(codec);
    if (error != ESP_OK)
        return report_error(preview, "decode pixels", error, codec, width, height, bytes, &decoded, required, io.out_size);
    if (io.out_size != required)
        return report_error(preview, "decoded length", ESP_ERR_INVALID_SIZE, codec, width, height, bytes, &decoded, required, io.out_size);
    /* The codec's clipper starts at the origin. Center explicitly here: each
     * output row scans VGA rows; x140..499 is reversed by clockwise270.
     * Tile 16x16 blocks so VGA PSRAM reads stay contiguous and fuse flip. */
    enum { TILE = 16U };
    const unsigned crop_left = (USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH - USBD_CAMERA_JPEG_PREVIEW_HEIGHT) / 2U;
    uint16_t tile[TILE][TILE];
    for (unsigned y0 = 0; y0 < USBD_CAMERA_JPEG_PREVIEW_HEIGHT; y0 += TILE) {
        const unsigned bh = y0 + TILE <= USBD_CAMERA_JPEG_PREVIEW_HEIGHT
                                ? TILE : USBD_CAMERA_JPEG_PREVIEW_HEIGHT - y0;
        const unsigned col0 = crop_left + USBD_CAMERA_JPEG_PREVIEW_HEIGHT - 1U - y0;
        for (unsigned x0 = 0; x0 < USBD_CAMERA_JPEG_PREVIEW_WIDTH; x0 += TILE) {
            const unsigned bw = x0 + TILE <= USBD_CAMERA_JPEG_PREVIEW_WIDTH
                                    ? TILE : USBD_CAMERA_JPEG_PREVIEW_WIDTH - x0;
            for (unsigned dx = 0; dx < bw; ++dx) {
                const unsigned x = x0 + dx;
                const unsigned vga_row = flip ? (USBD_CAMERA_JPEG_PREVIEW_WIDTH - 1U - x) : x;
                const uint16_t *src_row = preview->vga + (size_t)vga_row * USBD_CAMERA_JPEG_PREVIEW_VGA_WIDTH;
                for (unsigned dy = 0; dy < bh; ++dy)
                    tile[dy][dx] = src_row[col0 - dy];
            }
            for (unsigned dy = 0; dy < bh; ++dy) {
                uint16_t *dst = output + (size_t)(y0 + dy) * USBD_CAMERA_JPEG_PREVIEW_WIDTH + x0;
                for (unsigned dx = 0; dx < bw; ++dx)
                    dst[dx] = tile[dy][dx];
            }
        }
    }
    preview->vga_valid = true;
    if (!preview->success_reported) {
        preview->success_reported = true;
        ESP_LOGI(TAG, "local JPEG preview ready: %" PRIu32 "x%" PRIu32
                      " -> 640x480 RGB565 (%d bytes), centered x140..499 /rotate270 ->480x360",
                 width, height, io.out_size);
    }
    return ESP_OK;
}

const uint16_t *usbd_camera_jpeg_preview_vga(const usbd_camera_jpeg_preview_t *preview)
{
    return preview && preview->vga_valid ? preview->vga : NULL;
}

esp_err_t usbd_camera_jpeg_preview_reset(usbd_camera_jpeg_preview_t *preview)
{
    if (!preview) return ESP_ERR_INVALID_ARG;
    preview->vga_valid = false;
    if (preview->decoder) jpeg_dec_close(preview->decoder);
    preview->decoder = NULL;
    const esp_err_t error = create_decoder(preview);
    if (error == ESP_OK && !preview->decoder) return ESP_ERR_INVALID_RESPONSE;
    if (error != ESP_OK && preview->decoder) {
        jpeg_dec_close(preview->decoder);
        preview->decoder = NULL;
    }
    return error;
}

void usbd_camera_jpeg_preview_close(usbd_camera_jpeg_preview_t *preview)
{
    if (!preview) return;
    if (preview->decoder) jpeg_dec_close(preview->decoder);
    heap_caps_free(preview->vga);
    heap_caps_free(preview);
}
