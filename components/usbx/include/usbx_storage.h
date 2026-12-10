// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define USBX_STORAGE_BLOCK_SIZE 512u

/* Register once before selecting STORAGE. The USB owner calls all operations
 * serially in task context, including open/close on each mode entry/exit.
 * The backing volume must not be mounted locally while it is exported.
 * Callbacks return only after completing I/O; sync must make writes durable.
 * ctx and the referenced backend remain valid until a successful replacement.
 */
typedef struct {
    void *ctx;
    esp_err_t (*open)(void *ctx, uint32_t *block_count);
    esp_err_t (*read)(void *ctx, uint64_t offset, void *buffer, size_t length);
    esp_err_t (*write)(void *ctx, uint64_t offset, const void *buffer, size_t length);
    esp_err_t (*sync)(void *ctx);
    esp_err_t (*close)(void *ctx);
} usbx_storage_backend_t;

/* Copies the callbacks. Replacing an active or opening backend is rejected. */
esp_err_t usbx_storage_configure(const usbx_storage_backend_t *backend);

#ifdef __cplusplus
}
#endif
