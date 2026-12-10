// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdbool.h>
#include "esp_blockdev.h"
#include "esp_err.h"

/* Single-owner facade for the pinned NAND WL BDL. Capacity and write/erase
 * geometry are unchanged. It requires overwrite-capable pages with 0xff trim.
 * A successful wrap transfers source ownership; release always consumes both
 * handles, including on a sync/release error. Failure leaves source with caller.
 * cache_bytes is 0..64 KiB; cache allocation failure falls back to uncached IO. */
esp_err_t usbd_storage_blockdev_wrap(esp_blockdev_handle_t source, size_t cache_bytes,
                                    esp_blockdev_handle_t *out);

/* The callback reads one within-page slice. Corrected ECC requests the original
 * full-page read/refresh path instead; never refresh from a partial buffer. */
typedef esp_err_t (*usbd_blockdev_read_slice_fn)(esp_blockdev_handle_t source, uint8_t *out,
                                                uint64_t address, size_t length,
                                                bool *full_page_required);
/* Configure only while IO is quiescent, before mounting. A cache allocation
 * fallback returns NOT_SUPPORTED and retains the original read geometry. */
esp_err_t usbd_storage_blockdev_enable_small_reads(esp_blockdev_handle_t dev,
                                                  usbd_blockdev_read_slice_fn read_slice,
                                                  size_t granule);
/* Optional observer set to true when release_pages() consumes this handle.
 * Callers must keep the pointed flag alive until release completes. */
void usbd_storage_blockdev_set_release_flag(esp_blockdev_handle_t dev, bool *released);
