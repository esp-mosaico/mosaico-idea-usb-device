// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/spi_master.h"
#include "esp_blockdev.h"
#include "esp_err.h"

typedef struct {
    esp_blockdev_handle_t blockdev;
    spi_device_handle_t spi;
    bool bus_initialized;
    bool mounted;
    bool blockdev_released;
} usbd_nand_t;

esp_err_t usbd_nand_open(usbd_nand_t *nand);
esp_err_t usbd_nand_close(usbd_nand_t *nand);

typedef struct {
    uint32_t calls, page_reads, programs, erases, status_reads, errors;
    uint32_t metadata_hits, metadata_misses, metadata_skipped_ecc;
    uint64_t spi_us;
} usbd_nand_profile_t;
void usbd_nand_profile_reset(void);
void usbd_nand_profile_get(usbd_nand_profile_t *out);
