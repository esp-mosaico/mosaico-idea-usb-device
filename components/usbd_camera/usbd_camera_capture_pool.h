// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define USBD_CAMERA_CAPTURE_BUFFERS 2U

/* Configure only after checked controller teardown. Zero releases the reserve.
 * A driver lease prevents replacement/release even during a failed teardown. */
esp_err_t usbd_camera_backup_pool_configure(size_t capacity);
size_t usbd_camera_backup_pool_capacity(void);

/* Private hooks for the SHA-pinned DVP controller's backup allocation only. */
void *usbd_camera_backup_alloc(size_t alignment, size_t size, uint32_t caps);
void usbd_camera_backup_free(void *buffer);

/* Raw MMAPs lease the reserve; an unexposed 4 KiB sink accepts dropped DMA
 * chunks without allocating another full-resolution picture. */
void *usbd_camera_stream_alloc(size_t alignment, size_t size, uint32_t caps);
void *usbd_camera_discard_alloc(size_t alignment, size_t size, uint32_t caps);
void usbd_camera_discard_free(void *buffer);
bool usbd_camera_discard_is_buffer(const void *buffer);
size_t usbd_camera_discard_sync_bytes(const void *buffer, size_t size);
