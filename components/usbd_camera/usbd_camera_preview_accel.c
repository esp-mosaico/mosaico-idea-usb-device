// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_preview_accel.h"
#if USBD_CAMERA_PPA
#include <stddef.h>
#include <stdatomic.h>
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "usbd_preview";
static ppa_client_handle_t client;
static bool mirror_x;
static atomic_uint state, frames, bad; /* 0 unchecked, 1 verified, 2 disabled */

static esp_err_t transpose(const uint16_t *source, uint16_t *destination,
                            uint32_t width, uint32_t height)
{
    const ppa_srm_oper_config_t op = {
        .in = {.buffer = source, .pic_w = height, .pic_h = width,
               .block_w = height, .block_h = width, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .out = {.buffer = destination, .buffer_size = width * height * 2U,
                .pic_w = width, .pic_h = height, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .rotation_angle = PPA_SRM_ROTATION_ANGLE_90,
        .scale_x = 1.0f, .scale_y = 1.0f,
        .mirror_x = mirror_x, .mirror_y = !mirror_x,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    return ppa_do_scale_rotate_mirror(client, &op);
}

static bool exact(const uint16_t *source, const uint16_t *destination,
                   uint32_t width, uint32_t height)
{
    for (uint32_t y = 0; y < height; ++y)
        for (uint32_t x = 0; x < width; ++x)
            if (destination[(size_t)y * width + x] != source[(size_t)x * height + y])
                return false;
    return true;
}

static bool self_check(void)
{
    /* Exercise every RGB565 bit with a non-square, position-dependent image.
     * Never let a uniform first camera frame validate the wrong orientation. */
    uint16_t *pattern = heap_caps_aligned_alloc(128, 2048, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pattern)
        return false;
    for (unsigned i = 0; i < 512U; ++i)
        pattern[i] = (uint16_t)((i * 40503U) ^ (i >> 2U) ^ 0x963cU);
    bool valid = false;
    for (unsigned attempt = 0; attempt < 2U && !valid; ++attempt) {
        mirror_x = attempt == 0U;
        valid = transpose(pattern, pattern + 512U, 32U, 16U) == ESP_OK &&
                exact(pattern, pattern + 512U, 32U, 16U);
    }
    heap_caps_free(pattern);
    return valid;
}

bool usbd_camera_preview_accel_transpose(const uint16_t *source, uint16_t *destination,
                                         uint32_t width, uint32_t height, void *verify)
{
    if (atomic_load(&state) == 2U || !source || !destination ||
        (((uintptr_t)source | (uintptr_t)destination | (width * height * 2U)) & 127U))
        return false;
    if (!client) {
        const ppa_client_config_t config = {.oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1,
                                           .data_burst_length = PPA_DATA_BURST_LENGTH_32};
        if (ppa_register_client(&config, &client) != ESP_OK || !self_check()) {
            atomic_store(&state, 2U);
            ESP_LOGW(TAG, "PPA exact transpose unavailable; using tiled CPU fallback");
            return false;
        }
        ESP_LOGI(TAG, "PPA exact RGB565 transpose verified (mirror_x=%d)", mirror_x);
    }
    if (transpose(source, destination, width, height) != ESP_OK ||
        ((verify || atomic_load(&state) == 0U) && !exact(source, destination, width, height))) {
        atomic_fetch_add(&bad, 1U);
        atomic_store(&state, 2U);
        ESP_LOGE(TAG, "PPA transpose failed exact check; using tiled CPU fallback");
        return false;
    }
    atomic_store(&state, 1U);
    atomic_fetch_add(&frames, 1U);
    return true;
}

esp_err_t usbd_camera_preview_accel_close(void)
{
    if (!client)
        return ESP_OK;
    /* All calls above are synchronous and the mailbox remains READING until
     * their return. Never release its memory before checked deregistration. */
    esp_err_t error = ppa_unregister_client(client);
    if (error == ESP_OK)
        client = NULL;
    return error;
}

void usbd_camera_preview_accel_diagnostics(unsigned result[3])
{
    result[0] = atomic_load(&state);
    result[1] = atomic_load(&frames);
    result[2] = atomic_load(&bad);
}
#else
bool usbd_camera_preview_accel_transpose(const uint16_t *source, uint16_t *destination,
                                         uint32_t width, uint32_t height, void *verify)
{
    (void)source; (void)destination; (void)width; (void)height; (void)verify;
    return false;
}
esp_err_t usbd_camera_preview_accel_close(void) { return ESP_OK; }
void usbd_camera_preview_accel_diagnostics(unsigned result[3])
{
    result[0] = 2U; result[1] = result[2] = 0U;
}
#endif
