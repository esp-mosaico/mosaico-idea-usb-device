// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdint.h>
#include "driver/spi_master.h"

typedef struct {
    uint32_t hits;
    uint32_t misses;
    uint32_t skipped_ecc;
    uint32_t invalidated;
} usbd_storage_metadata_stats_t;

/* Bind only the owned NAND SPI handle. Begin/end/reset require quiescent NAND
 * IO; driver calls remain serialized by the existing NAND mutex. Allocation
 * failure leaves uncached pass-through IO. End frees all cache storage. */
void usbd_storage_metadata_begin(spi_device_handle_t spi);
void usbd_storage_metadata_end(void);
void usbd_storage_metadata_reset(void);
void usbd_storage_metadata_clear_stats(void);
/* Atomic counters are session-cumulative and remain readable after end. */
void usbd_storage_metadata_get(usbd_storage_metadata_stats_t *out);
