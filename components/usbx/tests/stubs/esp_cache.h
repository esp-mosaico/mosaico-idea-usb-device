// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include "esp_err.h"
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
static inline esp_err_t esp_cache_msync(void *p, size_t n, int flags) {(void)p;(void)n;(void)flags;return ESP_OK;}
