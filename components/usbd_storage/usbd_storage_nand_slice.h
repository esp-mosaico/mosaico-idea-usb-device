// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_blockdev.h"
#include "esp_err.h"

/* Internal adapter for the pinned NAND WL BDL, whose geometry remains intact.
 * One within-page read, serialized by the original NAND mutex. Corrected ECC
 * asks the facade to retry through full-page read/refresh after mutex release. */
esp_err_t usbd_nand_read_slice(esp_blockdev_handle_t source, uint8_t *out,
                              uint64_t address, size_t length, bool *full_page_required);
