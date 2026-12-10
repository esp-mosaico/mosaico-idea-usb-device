// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_capture_pool.h"

#include <stdbool.h>
#include <stdatomic.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"

#define POOL_ALIGNMENT 128U
#define POOL_MAX_BYTES (2U * 1024U * 1024U)
#define DISCARD_BYTES 4096U
static _Atomic(void *) discard_buffer;

static struct {
    portMUX_TYPE lock;
    void *buffer[USBD_CAMERA_CAPTURE_BUFFERS];
    size_t capacity;
    unsigned leases;
    bool configuring, allocating_sink;
} pool = {.lock = portMUX_INITIALIZER_UNLOCKED};

esp_err_t usbd_camera_backup_pool_configure(size_t capacity)
{
    if (capacity > POOL_MAX_BYTES || capacity % POOL_ALIGNMENT)
        return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&pool.lock);
    if (pool.leases || pool.configuring || pool.allocating_sink || atomic_load(&discard_buffer)) {
        portEXIT_CRITICAL(&pool.lock);
        return ESP_ERR_INVALID_STATE;
    }
    if (capacity == pool.capacity) {
        portEXIT_CRITICAL(&pool.lock);
        return ESP_OK;
    }
    pool.configuring = true;
    portEXIT_CRITICAL(&pool.lock);

    void *next[USBD_CAMERA_CAPTURE_BUFFERS] = {0};
    bool complete = true;
    for (unsigned i = 0; capacity && i < USBD_CAMERA_CAPTURE_BUFFERS; ++i) {
        next[i] = heap_caps_aligned_alloc(POOL_ALIGNMENT, capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        if (!next[i]) {
            complete = false;
            break;
        }
    }
    portENTER_CRITICAL(&pool.lock);
    void *previous[USBD_CAMERA_CAPTURE_BUFFERS] = {0};
    if (complete) {
        for (unsigned i = 0; i < USBD_CAMERA_CAPTURE_BUFFERS; ++i) {
            previous[i] = pool.buffer[i];
            pool.buffer[i] = next[i];
        }
        pool.capacity = capacity;
    }
    pool.configuring = false;
    portEXIT_CRITICAL(&pool.lock);
    for (unsigned i = 0; i < USBD_CAMERA_CAPTURE_BUFFERS; ++i)
        heap_caps_free(complete ? previous[i] : next[i]);
    return complete ? ESP_OK : ESP_ERR_NO_MEM;
}

size_t usbd_camera_backup_pool_capacity(void)
{
    portENTER_CRITICAL(&pool.lock);
    size_t capacity = pool.capacity;
    portEXIT_CRITICAL(&pool.lock);
    return capacity;
}

void *usbd_camera_backup_alloc(size_t alignment, size_t size, uint32_t caps)
{
    portENTER_CRITICAL(&pool.lock);
    if (pool.configuring) {
        portEXIT_CRITICAL(&pool.lock);
        return NULL;
    }
    if (pool.buffer[0]) {
        /* The reserve is PSRAM DMA storage, never an internal-memory fallback. */
        bool valid = !pool.leases && size && size <= pool.capacity && alignment &&
                     !(alignment & (alignment - 1)) && alignment <= POOL_ALIGNMENT &&
                     caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        void *buffer = valid ? pool.buffer[0] : NULL;
        if (valid)
            pool.leases = 1U;
        portEXIT_CRITICAL(&pool.lock);
        return buffer;
    }
    portEXIT_CRITICAL(&pool.lock);
    return heap_caps_aligned_alloc(alignment, size, caps);
}

void usbd_camera_backup_free(void *buffer)
{
    if (!buffer)
        return;
    portENTER_CRITICAL(&pool.lock);
    for (unsigned i = 0; i < USBD_CAMERA_CAPTURE_BUFFERS; ++i)
        if (buffer == pool.buffer[i]) {
            pool.leases &= ~(1U << i);
            portEXIT_CRITICAL(&pool.lock);
            return;
        }
    portEXIT_CRITICAL(&pool.lock);
    heap_caps_free(buffer);
}

void *usbd_camera_stream_alloc(size_t alignment, size_t size, uint32_t caps)
{
    const uint32_t allowed = MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_8BIT | MALLOC_CAP_CACHE_ALIGNED;
    portENTER_CRITICAL(&pool.lock);
    if (pool.configuring) {
        portEXIT_CRITICAL(&pool.lock);
        return NULL;
    }
    bool compatible = pool.buffer[0] && size && size <= pool.capacity && alignment &&
                      !(alignment & (alignment - 1U)) && alignment <= POOL_ALIGNMENT &&
                      (caps & MALLOC_CAP_SPIRAM) &&
                      !(caps & ~allowed);
    void *result = NULL;
    if (compatible)
        for (unsigned i = 0; i < USBD_CAMERA_CAPTURE_BUFFERS; ++i)
            if (!(pool.leases & (1U << i))) {
                result = pool.buffer[i];
                pool.leases |= 1U << i;
                break;
            }
    portEXIT_CRITICAL(&pool.lock);
    return result ? result : heap_caps_aligned_alloc(alignment, size, caps);
}

void *usbd_camera_discard_alloc(size_t alignment, size_t size, uint32_t caps)
{
    portENTER_CRITICAL(&pool.lock);
    bool enabled = pool.buffer[0] != NULL;
    if (enabled && (pool.configuring || pool.allocating_sink || atomic_load(&discard_buffer) ||
                    !size || size > POOL_MAX_BYTES || !alignment || alignment > POOL_ALIGNMENT ||
                    (alignment & (alignment - 1U)) || caps != (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA))) {
        portEXIT_CRITICAL(&pool.lock);
        return NULL;
    }
    if (enabled)
        pool.allocating_sink = true;
    portEXIT_CRITICAL(&pool.lock);
    if (!enabled)
        return usbd_camera_backup_alloc(alignment, size, caps);
    void *buffer = heap_caps_aligned_alloc(POOL_ALIGNMENT, DISCARD_BYTES, caps);
    portENTER_CRITICAL(&pool.lock);
    atomic_store(&discard_buffer, buffer);
    pool.allocating_sink = false;
    portEXIT_CRITICAL(&pool.lock);
    return buffer;
}

void usbd_camera_discard_free(void *buffer)
{
    if (buffer && buffer == atomic_load(&discard_buffer)) {
        /* The checked controller delete is the sole caller. No DMA or ISR
         * may retain this address when it clears the published sink. */
        atomic_store(&discard_buffer, NULL);
        heap_caps_free(buffer);
    } else
        usbd_camera_backup_free(buffer);
}

bool IRAM_ATTR usbd_camera_discard_is_buffer(const void *buffer)
{
    return buffer && buffer == atomic_load(&discard_buffer);
}

size_t IRAM_ATTR usbd_camera_discard_sync_bytes(const void *buffer, size_t size)
{
    return usbd_camera_discard_is_buffer(buffer) ? DISCARD_BYTES : size;
}
