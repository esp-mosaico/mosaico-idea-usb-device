// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Optional configuration for reusing usbd_storage in another application.
 * Call before usbd_storage_open(); NULL restores the defaults. */
typedef struct {
    /* Directory under /nand holding the sharded disk image (default "/nand/usb-port/udisk"). */
    const char *image_dir;
    /* Capacity in bytes (multiple of 64 KiB, 4 MiB..96 MiB; 0 = CONFIG_USBD_STORAGE_MIB MiB). */
    uint64_t size_bytes;
} usbd_storage_config_t;

esp_err_t usbd_storage_configure(const usbd_storage_config_t *cfg);

/* A single USB owner must serialize all calls. The backing FAT filesystem must
 * not be mounted locally while this interface is open. Opening may allocate a
 * new image, but never formats the retained NAND filesystem or an existing
 * image. Capacity is returned in fixed 512-byte logical sectors. */
esp_err_t usbd_storage_open(uint32_t *block_count);

/* Byte-addressed IO supports partial sectors. Writes are durable after sync;
 * the owner must sync on host flush/eject and before leaving the USB mode. */
esp_err_t usbd_storage_read(uint64_t offset, void *buffer, size_t length);
esp_err_t usbd_storage_write(uint64_t offset, const void *buffer, size_t length);
esp_err_t usbd_storage_sync(void);

/* Sync and release all backing handles and the chunk buffer. A sync failure is
 * returned even though resources are released. Closing a closed image is OK. */
esp_err_t usbd_storage_close(void);

/* Read-only phase/IO counters for diagnosing a retained disk. Any task may
 * call this; no filesystem operations are performed. Returns bytes or -1. */
int usbd_storage_diagnostics(char *out, size_t capacity);

#ifdef __cplusplus
}
#endif
