// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_allocator.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "nvs.h"

static atomic_bool restored, saved;
static atomic_int restore_result = ESP_ERR_INVALID_STATE;
static atomic_int save_result = ESP_ERR_INVALID_STATE;

void usbd_storage_allocator_reset(void)
{
    atomic_store(&restored, false);
    atomic_store(&saved, false);
    atomic_store(&restore_result, ESP_ERR_INVALID_STATE);
    atomic_store(&save_result, ESP_ERR_INVALID_STATE);
}

void usbd_storage_allocator_get(usbd_storage_allocator_stats_t *out)
{
    if (!out) return;
    *out = (usbd_storage_allocator_stats_t){
        .restored = atomic_load(&restored), .saved = atomic_load(&saved),
        .restore_result = atomic_load(&restore_result), .save_result = atomic_load(&save_result),
    };
}

esp_err_t usbd_storage_allocator_restore(esp_blockdev_handle_t dev)
{
    atomic_store(&restored, false);
    nvs_handle_t handle;
    esp_err_t err = nvs_open_from_partition("nvs", "usbd_alloc", NVS_READONLY, &handle);
    void *blob = NULL;
    if (err == ESP_OK) {
        size_t bytes = 0;
        err = nvs_get_blob(handle, "la_state", NULL, &bytes);
        if (err == ESP_OK && (bytes < USBD_ALLOCATOR_HEADER_BYTES || bytes > USBD_ALLOCATOR_MAX_BLOB_BYTES)) {
            err = ESP_ERR_INVALID_RESPONSE;
        }
        if (err == ESP_OK) {
            blob = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!blob) err = ESP_ERR_NO_MEM;
        }
        if (err == ESP_OK) err = nvs_get_blob(handle, "la_state", blob, &bytes);
        if (err == ESP_OK && !usbd_allocator_blob_valid(blob, bytes)) err = ESP_ERR_INVALID_RESPONSE;
        if (err == ESP_OK) err = usbd_vfs_allocator_import(dev, blob, bytes);
        nvs_close(handle);
    }
    heap_caps_free(blob);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_ERR_NOT_FOUND;
    atomic_store(&restore_result, err);
    atomic_store(&restored, err == ESP_OK);
    return err;
}

void *usbd_storage_allocator_prepare(esp_blockdev_handle_t dev, size_t *bytes)
{
    atomic_store(&saved, false);
    if (!bytes) {
        atomic_store(&save_result, ESP_ERR_INVALID_ARG);
        return NULL;
    }
    *bytes = 0;
    size_t needed = 0;
    esp_err_t err = usbd_vfs_allocator_export(dev, NULL, 0, &needed);
    void *blob = NULL;
    if (err == ESP_OK) {
        blob = heap_caps_malloc(needed, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!blob) err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) err = usbd_vfs_allocator_export(dev, blob, needed, bytes);
    if (err != ESP_OK) {
        heap_caps_free(blob);
        blob = NULL;
        *bytes = 0;
    }
    atomic_store(&save_result, err);
    return blob;
}

void usbd_storage_allocator_commit(void *blob, size_t bytes, bool closed_ok)
{
    if (!blob) {
        atomic_store(&saved, false);
        if (!closed_ok && atomic_load(&save_result) == ESP_OK) {
            atomic_store(&save_result, ESP_ERR_INVALID_STATE);
        }
        return;
    }
    esp_err_t err = closed_ok ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK && !usbd_allocator_blob_valid(blob, bytes)) err = ESP_ERR_INVALID_RESPONSE;
    if (err == ESP_OK) {
        nvs_handle_t handle;
        err = nvs_open_from_partition("nvs", "usbd_alloc", NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            /* Skip rewriting NVS when the checkpoint matches what is already persisted. */
            bool unchanged = false;
            size_t existing_bytes = 0;
            if (nvs_get_blob(handle, "la_state", NULL, &existing_bytes) == ESP_OK &&
                existing_bytes == bytes) {
                void *existing = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (existing) {
                    if (nvs_get_blob(handle, "la_state", existing, &existing_bytes) == ESP_OK &&
                        existing_bytes == bytes && memcmp(existing, blob, bytes) == 0) {
                        unchanged = true;
                    }
                    heap_caps_free(existing);
                }
            }
            if (!unchanged) {
                err = nvs_set_blob(handle, "la_state", blob, bytes);
                if (err == ESP_OK) err = nvs_commit(handle);
            }
            nvs_close(handle);
        }
    }
    heap_caps_free(blob);
    atomic_store(&save_result, err);
    atomic_store(&saved, err == ESP_OK);
}
