// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define USBD_IMAGE_SECTOR_BYTES 512U
#define USBD_IMAGE_CHUNK_BYTES (64U * 1024U)
#define USBD_IMAGE_PATH_BYTES 192U
#define USBD_IMAGE_MAX_BYTES (96ULL * 1024U * 1024U)
#define USBD_IMAGE_SPACE_UNKNOWN UINT64_MAX
#define USBD_IMAGE_LOG_RECORD_BYTES 1024U
#define USBD_IMAGE_LOG_RECORDS 128U

typedef struct {
    uint8_t *buffer;
    uint64_t bytes;
    uint32_t manifest_version;
    uint32_t chunk;
    uint64_t dirty_sectors[2];
    uint32_t log_records;
    int fd;
    int log_fd;
    bool log_present;
    bool log_tail;
    bool fd_writable;
    bool log_writable;
    bool loaded;
    bool dirty;
    bool modified;
    bool creating;
    char path[USBD_IMAGE_PATH_BYTES];
    char final_path[USBD_IMAGE_PATH_BYTES];
} usbd_image_t;

/* New images are exclusively staged and fully allocated. Existing images need
 * a valid manifest; each shard is checked when opened, before any access.
 * SPACE_UNKNOWN opens existing images without a whole-filesystem space scan;
 * a missing image returns NOT_FOUND without creating anything. */
esp_err_t usbd_image_open(usbd_image_t *image, const char *path, uint64_t new_bytes,
                          uint64_t available_bytes, bool *created);
esp_err_t usbd_image_read(usbd_image_t *image, uint64_t offset, void *buffer, size_t length);
esp_err_t usbd_image_write(usbd_image_t *image, uint64_t offset, const void *buffer, size_t length);
esp_err_t usbd_image_sync(usbd_image_t *image);
esp_err_t usbd_image_validate_fat(usbd_image_t *image);
/* Called only after formatting and syncing a newly allocated image. */
esp_err_t usbd_image_commit(usbd_image_t *image);
esp_err_t usbd_image_close(usbd_image_t *image);
