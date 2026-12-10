// SPDX-License-Identifier: Apache-2.0
#include <stdatomic.h>
#include "app_display.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "iris_ota_support.h"
#include "nvs_flash.h"
#include "usbd_cam.h"
#include "usbd_gsp.h"
#include "usbd_net.h"
#include "usbd_screen.h"
#include "ui_bundle.h"
#include "usbx_camera.h"

static const char *TAG = "usb_device";

/* The composition root retains owned handles, never controller internals. */
static struct {
    esp_gsp_handle_t ui;
} application;

static void alloc_failed(size_t size, uint32_t caps, const char *function)
{
    static atomic_bool busy;
    if (xPortInIsrContext() || atomic_exchange(&busy, true)) {
        return;
    }
    ESP_LOGW(TAG, "%s(%u, caps 0x%lx) failed; PSRAM %u free, %u largest; internal %u free, %u largest", function,
             (unsigned)size, (unsigned long)caps, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    atomic_store(&busy, false);
}

static esp_err_t capture_gsp_frame(uint16_t *dst, uint32_t timeout_ms, void *ctx)
{
    (void)ctx;
    return usbd_gsp_snapshot(dst, timeout_ms);
}

static esp_err_t peek_cam1_jpeg(uint8_t *out, size_t cap, size_t *out_size, void *ctx)
{
    (void)ctx;
    return usbd_cam_peek_jpeg(out, cap, out_size);
}

void app_main(void)
{
    heap_caps_register_failed_alloc_callback(alloc_failed);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_iris_boot_probe());
    ESP_ERROR_CHECK(nvs_flash_init());
    /* Recovery must remain reachable even when the UI bundle cannot be loaded. */
    iris_ota_support_start();

    esp_gsp_config_t config;
    const esp_err_t err = ui_bundle_open(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GSP UI unavailable (0x%x); Recovery RPC remains active", err);
        return;
    }
    esp_gsp_esp_lcd_config_t display;
    const esp_err_t display_err = app_display_init(&display);
    if (display_err != ESP_OK) {
        ESP_LOGE(TAG, "Display unavailable (0x%x); Recovery RPC remains active", display_err);
        return;
    }
    ESP_ERROR_CHECK(esp_gsp_esp_lcd_start(&config, &display, &application.ui));
    ESP_ERROR_CHECK(usbd_gsp_start(application.ui));
    const usbd_screen_config_t screen_cfg = {
        .width = 480,
        .height = 480,
        .default_quality = 92,
        .capture = capture_gsp_frame,
        .alt_width = USBX_CAMERA_W,
        .alt_height = USBX_CAMERA_H,
        .alt_jpeg = peek_cam1_jpeg,
    };
    ESP_ERROR_CHECK_WITHOUT_ABORT(usbd_screen_start(&screen_cfg));
    /* Start network services and the configured Iris control transport. */
    ESP_ERROR_CHECK_WITHOUT_ABORT(usbd_net_start());
}
