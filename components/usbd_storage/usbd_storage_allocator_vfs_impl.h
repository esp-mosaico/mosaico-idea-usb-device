// SPDX-License-Identifier: Apache-2.0
// Appended only to the exact-pinned esp_littlefs.c translation unit.
#include "usbd_storage_allocator.h"

static esp_err_t usbd_allocator_vfs_result(int result)
{
    switch (result) {
    case 0: return ESP_OK;
    case LFS_ERR_NOMEM: return ESP_ERR_NO_MEM;
    case LFS_ERR_BADF: return ESP_ERR_INVALID_STATE;
    case LFS_ERR_NOSPC: return ESP_ERR_NOT_SUPPORTED;
    case LFS_ERR_INVAL: return ESP_ERR_INVALID_RESPONSE;
    case LFS_ERR_CORRUPT: return ESP_ERR_INVALID_CRC;
    default: return ESP_FAIL;
    }
}

esp_err_t usbd_vfs_allocator_export(esp_blockdev_handle_t dev, void *blob, size_t capacity, size_t *bytes)
{
    int index;
    esp_err_t err = esp_littlefs_by_blockdev(dev, &index);
    if (err != ESP_OK) return err;
    esp_littlefs_t *efs = _efs[index];
    if (sem_take(efs) != pdTRUE) return ESP_ERR_INVALID_STATE;
    if (!efs->fs || !efs->cache_size || efs->fd_count || efs->file || efs->fs->mlist) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        err = usbd_allocator_vfs_result(usbd_lfs_allocator_export(efs->fs, blob, capacity, bytes));
    }
    sem_give(efs);
    return err;
}

esp_err_t usbd_vfs_allocator_import(esp_blockdev_handle_t dev, const void *blob, size_t bytes)
{
    int index;
    esp_err_t err = esp_littlefs_by_blockdev(dev, &index);
    if (err != ESP_OK) return err;
    esp_littlefs_t *efs = _efs[index];
    if (sem_take(efs) != pdTRUE) return ESP_ERR_INVALID_STATE;
    if (!efs->fs || !efs->cache_size || efs->fd_count || efs->file || efs->fs->mlist) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        err = usbd_allocator_vfs_result(usbd_lfs_allocator_import(efs->fs, blob, bytes));
    }
    sem_give(efs);
    return err;
}
