// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "mosaico_module_camera.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USBD_CAMERA_SENSOR_FORMATS 16U
#define USBD_CAMERA_JPEG_CAPACITY (1024U * 1024U)

typedef struct {
    uint32_t width, height;
    uint32_t pixel_format; /* V4L2 FOURCC; native sensor output only. */
    uint32_t frame_rate;
} usbd_camera_sensor_format_t;

typedef struct {
    uint16_t pid;
    uint8_t count;
    bool truncated;
    char name[16];
    usbd_camera_sensor_format_t formats[USBD_CAMERA_SENSOR_FORMATS];
} usbd_camera_sensor_caps_t;

/* Call after mosaico_camera_new() and before mosaico_camera_open(). Probe
 * reads the detected sensor's compiled format table; it allocates no image
 * buffers and never changes its native format. The existing camera lease and
 * power ownership remain with the BSP handle. */
esp_err_t usbd_camera_sensor_probe(mosaico_camera_handle_t camera, usbd_camera_sensor_caps_t *caps);

/* Select an exact native format before MMAP/controller allocation. JPEG uses
 * one capacity consistently for MMAP, controller backup, DMA and cache bounds;
 * use USBD_CAMERA_JPEG_CAPACITY. Capacity must be a multiple of 128 bytes and
 * must not exceed that limit. Pass zero for raw UYVY/YUYV. The caller retains
 * its chosen BSP buffer_count and frame timeout. A failed cleanup retains the
 * BSP handle; use the normal checked mosaico_camera_del() retry path. */
esp_err_t usbd_camera_sensor_configure(mosaico_camera_handle_t camera, uint32_t width, uint32_t height,
                                     uint32_t pixel_format, size_t jpeg_capacity);
/* Capture-owner diagnostic only; reads live SC timing without changing it. */
esp_err_t usbd_camera_sensor_timing(mosaico_camera_handle_t camera, uint32_t values[10]);

#ifdef __cplusplus
}
#endif
