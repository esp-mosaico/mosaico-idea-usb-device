// SPDX-License-Identifier: Apache-2.0
#include "usbd_screen.h"

#include <stdbool.h>
#include <string.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "usbd_jpeg.h"

static const char *TAG = "usbd_screen";

#define DEFAULT_W 480U
#define DEFAULT_H 480U
#define DEFAULT_QUALITY 92U
#define DEFAULT_JPEG_CAP (320U * 1024U)

static struct {
    usbd_screen_config_t cfg;
    uint16_t *snap;
    uint8_t *jpg;
    size_t jpg_cap, jpg_size;
    bool busy;
} c;

static esp_err_t screen_begin(const esp_iris_media_desc_t *requested, esp_iris_media_desc_t *actual,
                              uint32_t *total_size, void *ctx)
{
    (void)ctx;
    ESP_RETURN_ON_FALSE(actual && total_size, ESP_ERR_INVALID_ARG, TAG, "args");
    ESP_RETURN_ON_FALSE(!c.busy, ESP_ERR_INVALID_STATE, TAG, "capture in progress");
    if (c.cfg.alt_jpeg && requested && requested->width == c.cfg.alt_width &&
        requested->height == c.cfg.alt_height) {
        ESP_RETURN_ON_ERROR(c.cfg.alt_jpeg(c.jpg, c.jpg_cap, &c.jpg_size, c.cfg.alt_ctx), TAG, "alt jpeg");
        c.busy = true;
        *actual = (esp_iris_media_desc_t){
            .width = c.cfg.alt_width,
            .height = c.cfg.alt_height,
            .format = ESP_IRIS_PIXEL_FORMAT_JPEG,
        };
        *total_size = (uint32_t)c.jpg_size;
        return ESP_OK;
    }
    const int quality = requested && requested->quality ? requested->quality : c.cfg.default_quality;
    ESP_RETURN_ON_FALSE(quality >= 1 && quality <= 100, ESP_ERR_INVALID_ARG, TAG, "quality");
    const int64_t t0 = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(c.cfg.capture(c.snap, 1000, c.cfg.capture_ctx), TAG, "snapshot");
    const int64_t t1 = esp_timer_get_time();
    ESP_RETURN_ON_ERROR(usbd_jpeg_encode_rgb565(c.snap, c.cfg.width, c.cfg.height, quality, true, c.jpg,
                                                c.jpg_cap, &c.jpg_size),
                        TAG, "encode");
    ESP_LOGI(TAG, "screenshot %u bytes q%d (snapshot %d ms, encode %d ms)", (unsigned)c.jpg_size, quality,
             (int)((t1 - t0) / 1000), (int)((esp_timer_get_time() - t1) / 1000));
    c.busy = true;
    *actual = (esp_iris_media_desc_t){
        .width = c.cfg.width,
        .height = c.cfg.height,
        .format = ESP_IRIS_PIXEL_FORMAT_JPEG,
        .quality = (uint16_t)quality,
    };
    *total_size = (uint32_t)c.jpg_size;
    return ESP_OK;
}

static esp_err_t screen_read(uint32_t offset, uint8_t *out, size_t capacity, size_t *out_size, void *ctx)
{
    (void)ctx;
    if (!c.busy || !out || !out_size || capacity == 0 || offset >= c.jpg_size) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t n = c.jpg_size - offset;
    if (n > capacity) {
        n = capacity;
    }
    memcpy(out, c.jpg + offset, n);
    *out_size = n;
    return ESP_OK;
}

static void screen_end(void *ctx)
{
    (void)ctx;
    c.busy = false;
}

esp_err_t usbd_screen_start(const usbd_screen_config_t *cfg)
{
    ESP_RETURN_ON_FALSE(cfg && cfg->capture, ESP_ERR_INVALID_ARG, TAG, "capture callback required");
    c.cfg = *cfg;
    if (c.cfg.width == 0) {
        c.cfg.width = DEFAULT_W;
    }
    if (c.cfg.height == 0) {
        c.cfg.height = DEFAULT_H;
    }
    if (c.cfg.default_quality == 0 || c.cfg.default_quality > 100) {
        c.cfg.default_quality = DEFAULT_QUALITY;
    }
    if (c.cfg.jpeg_cap < 1024U) {
        c.cfg.jpeg_cap = DEFAULT_JPEG_CAP;
    }

    ESP_RETURN_ON_ERROR(usbd_jpeg_init(), TAG, "jpeg");
    size_t got = 0;
    c.snap = usbd_jpeg_alloc((size_t)c.cfg.width * c.cfg.height * sizeof(uint16_t), false, &got);
    c.jpg = usbd_jpeg_alloc(c.cfg.jpeg_cap, true, &c.jpg_cap);
    if (!c.snap || !c.jpg) {
        heap_caps_free(c.snap);
        heap_caps_free(c.jpg);
        c.snap = NULL;
        c.jpg = NULL;
        c.jpg_cap = 0;
        ESP_LOGE(TAG, "buffers");
        return ESP_ERR_NO_MEM;
    }
    const esp_iris_screen_backend_t backend = {
        .begin = screen_begin,
        .read = screen_read,
        .end = screen_end,
    };
    esp_err_t err = esp_iris_screen_register(&backend);
    if (err != ESP_OK) {
        heap_caps_free(c.snap);
        heap_caps_free(c.jpg);
        c.snap = NULL;
        c.jpg = NULL;
        c.jpg_cap = 0;
        ESP_LOGE(TAG, "register (%s)", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "Iris screenshots: %ux%u JPEG q%u", (unsigned)c.cfg.width, (unsigned)c.cfg.height,
             (unsigned)c.cfg.default_quality);
    return ESP_OK;
}
