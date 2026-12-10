// SPDX-License-Identifier: Apache-2.0
#include "usbd_jpeg.h"

#include "driver/jpeg_encode.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "usbd_jpeg";

static struct {
    jpeg_encoder_handle_t enc;
    SemaphoreHandle_t lock;
} j;

esp_err_t usbd_jpeg_init(void)
{
    if (j.enc) {
        return ESP_OK;
    }
    j.lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(j.lock, ESP_ERR_NO_MEM, TAG, "lock");
    const jpeg_encode_engine_cfg_t cfg = {.timeout_ms = 200};
    const esp_err_t error = jpeg_new_encoder_engine(&cfg, &j.enc);
    if (error != ESP_OK) {
        vSemaphoreDelete(j.lock);
        j.lock = NULL;
    }
    return error;
}

void *usbd_jpeg_alloc(size_t size, bool output, size_t *allocated)
{
    const jpeg_encode_memory_alloc_cfg_t cfg = {
        .buffer_direction = output ? JPEG_ENC_ALLOC_OUTPUT_BUFFER : JPEG_ENC_ALLOC_INPUT_BUFFER,
    };
    size_t got = 0;
    void *p = jpeg_alloc_encoder_mem(size, &cfg, &got);
    if (allocated) {
        *allocated = got;
    }
    return p;
}

static esp_err_t encode(const uint8_t *pixels, size_t source_bytes, int w, int h,
                         int quality, jpeg_enc_input_format_t source_format,
                         jpeg_down_sampling_type_t sampling, uint8_t *out,
                         size_t cap, size_t *size)
{
    if (size) *size = 0;
    ESP_RETURN_ON_FALSE(j.enc && j.lock && pixels && out && size && w > 0 && h > 0 &&
                       w <= 0x3fff && h <= 0x3fff && quality >= 1 && quality <= 100,
                       ESP_ERR_INVALID_ARG, TAG, "args");
    const uint64_t required = (uint64_t)(unsigned)w * (unsigned)h * 2U;
    /* The pinned encoder emits its baseline header before checking payload
     * capacity. Reserve a full KiB before entering it, and never narrow a size. */
    ESP_RETURN_ON_FALSE(required <= UINT32_MAX && required <= source_bytes &&
                       cap >= 1024U && cap <= UINT32_MAX,
                       ESP_ERR_INVALID_SIZE, TAG, "buffer size");
    const uintptr_t input_at = (uintptr_t)pixels, output_at = (uintptr_t)out;
    ESP_RETURN_ON_FALSE(input_at <= UINTPTR_MAX - (size_t)required && output_at <= UINTPTR_MAX - cap,
                       ESP_ERR_INVALID_ARG, TAG, "buffer range");
    ESP_RETURN_ON_FALSE(!(input_at < output_at + cap && output_at < input_at + (size_t)required),
                       ESP_ERR_INVALID_ARG, TAG, "overlapping buffers");
    const jpeg_encode_cfg_t cfg = {
        .width = (uint32_t)w,
        .height = (uint32_t)h,
        .src_type = source_format,
        .sub_sample = sampling,
        .image_quality = (uint32_t)quality,
    };
    uint32_t n = 0;
    if (xSemaphoreTake(j.lock, portMAX_DELAY) != pdTRUE) return ESP_ERR_TIMEOUT;
    /* esp_driver_jpeg writes CPU input back C2M (including unaligned cache
     * edges) immediately before DMA2D enqueue. Do not invalidate a row-packed
     * capture buffer M2C here: its compacted bytes are owned by this CPU task. */
    esp_err_t err = jpeg_encoder_process(j.enc, &cfg, pixels, (uint32_t)required, out, (uint32_t)cap, &n);
    xSemaphoreGive(j.lock);
    if (err == ESP_OK) {
        if (!n || n > cap) return ESP_ERR_INVALID_SIZE;
        *size = n;
    }
    return err;
}

esp_err_t usbd_jpeg_encode_rgb565(const uint16_t *px, int w, int h, int quality, bool full_chroma,
                                  uint8_t *out, size_t cap, size_t *size)
{
    return encode((const uint8_t *)px, SIZE_MAX, w, h, quality, JPEG_ENCODE_IN_FORMAT_RGB565,
                  full_chroma ? JPEG_DOWN_SAMPLING_YUV444 : JPEG_DOWN_SAMPLING_YUV422, out, cap, size);
}

esp_err_t usbd_jpeg_encode_yuv422(const uint8_t *uyvy, size_t source_bytes, int w, int h,
                                  int quality, uint8_t *out, size_t cap, size_t *size)
{
    if (size) *size = 0;
    ESP_RETURN_ON_FALSE(w > 0 && !(w & 1), ESP_ERR_INVALID_ARG, TAG, "UYVY width must be even");
    return encode(uyvy, source_bytes, w, h, quality, JPEG_ENCODE_IN_FORMAT_YUV422,
                  JPEG_DOWN_SAMPLING_YUV422, out, cap, size);
}
