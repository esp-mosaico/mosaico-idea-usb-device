// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_blockdev.h"
#include "esp_err.h"

#define USBD_ALLOCATOR_HEADER_BYTES 128U
#define USBD_ALLOCATOR_LOOKAHEAD_MAX 8192U
#define USBD_ALLOCATOR_MAX_BLOB_BYTES (USBD_ALLOCATOR_HEADER_BYTES + USBD_ALLOCATOR_LOOKAHEAD_MAX)
#define USBD_ALLOCATOR_CRC_OFFSET 124U
#define USBD_ALLOCATOR_HASH_OFFSET 80U
#define USBD_ALLOCATOR_MIN_FREE 64U

typedef struct {
    bool restored;
    bool saved;
    esp_err_t restore_result;
    esp_err_t save_result;
} usbd_storage_allocator_stats_t;

void usbd_storage_allocator_reset(void);
esp_err_t usbd_storage_allocator_restore(esp_blockdev_handle_t dev);
void *usbd_storage_allocator_prepare(esp_blockdev_handle_t dev, size_t *bytes);
/* Always consumes blob. NVS is written only after successful NAND close. */
void usbd_storage_allocator_commit(void *blob, size_t bytes, bool closed_ok);
void usbd_storage_allocator_get(usbd_storage_allocator_stats_t *out);

struct lfs;
int usbd_lfs_allocator_export(struct lfs *fs, void *blob, size_t capacity, size_t *bytes);
int usbd_lfs_allocator_import(struct lfs *fs, const void *blob, size_t bytes);
esp_err_t usbd_vfs_allocator_export(esp_blockdev_handle_t dev, void *blob, size_t capacity, size_t *bytes);
esp_err_t usbd_vfs_allocator_import(esp_blockdev_handle_t dev, const void *blob, size_t bytes);

static inline uint32_t usbd_allocator_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void usbd_allocator_put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (i * 8U));
}

static inline uint32_t usbd_allocator_crc(const uint8_t *blob, size_t bytes)
{
    static const uint32_t table[16] = {
        0x00000000U, 0x1db71064U, 0x3b6e20c8U, 0x26d930acU,
        0x76dc4190U, 0x6b6b51f4U, 0x4db26158U, 0x5005713cU,
        0xedb88320U, 0xf00f9344U, 0xd6d6a3e8U, 0xcb61b38cU,
        0x9b64c2b0U, 0x86d3d2d4U, 0xa00ae278U, 0xbdbdf21cU,
    };
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < bytes; ++i) {
        uint8_t byte = i >= USBD_ALLOCATOR_CRC_OFFSET && i < USBD_ALLOCATOR_CRC_OFFSET + 4U ? 0 : blob[i];
        crc ^= byte;
        crc = (crc >> 4) ^ table[crc & 0x0fU];
        crc = (crc >> 4) ^ table[crc & 0x0fU];
    }
    return ~crc;
}

static inline bool usbd_allocator_blob_valid(const void *data, size_t bytes)
{
    const uint8_t *blob = data;
    if (!blob || bytes < USBD_ALLOCATOR_HEADER_BYTES || bytes > USBD_ALLOCATOR_MAX_BLOB_BYTES) return false;
    static const uint8_t magic[8] = {'P','O','R','T','L','A','0','1'};
    for (unsigned i = 0; i < sizeof(magic); ++i) if (blob[i] != magic[i]) return false;
    return usbd_allocator_get32(blob + 8) == 1 &&
           usbd_allocator_get32(blob + 12) == USBD_ALLOCATOR_HEADER_BYTES &&
           usbd_allocator_get32(blob + 16) == bytes &&
           usbd_allocator_get32(blob + USBD_ALLOCATOR_CRC_OFFSET) == usbd_allocator_crc(blob, bytes);
}
