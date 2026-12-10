// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_blockdev.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "esp_heap_caps.h"

#define MAX_CACHE_BYTES (64U * 1024U)

typedef struct {
    uint64_t address;
    uint64_t age;
} cache_entry_t;

typedef struct {
    esp_blockdev_t device;
    esp_blockdev_handle_t source;
    cache_entry_t *entries;
    uint8_t *cache;
    size_t page, slots;
    uint64_t clock;
    uint64_t pending_address;
    bool pending;
    bool *released_flag;
    usbd_blockdev_read_slice_fn read_slice;
} usbd_blockdev_t;

static void invalidate_all(usbd_blockdev_t *s)
{
    if (s->entries) memset(s->entries, 0, s->slots * sizeof(*s->entries));
    s->clock = 0;
}

static void invalidate_range(usbd_blockdev_t *s, uint64_t address, size_t length)
{
    for (size_t i = 0; i < s->slots; ++i) {
        if (s->entries[i].age && s->entries[i].address >= address &&
            s->entries[i].address - address < length) {
            s->entries[i].age = 0;
        }
    }
}

static bool valid_range(const usbd_blockdev_t *s, uint64_t address, size_t length)
{
    return address <= s->device.geometry.disk_size && length <= s->device.geometry.disk_size - address &&
           address % s->page == 0 && length % s->page == 0;
}

/* A logical erase followed by a whole-page overwrite needs no Dhara deletion.
 * Keep only one pending erase, and honor it before unrelated mutations/barriers.
 * Do not clear it on failure: reads must still see the successful logical erase. */
static esp_err_t flush_pending(usbd_blockdev_t *s)
{
    if (!s->pending) return ESP_OK;
    esp_blockdev_cmd_arg_erase_t trim = {
        .start_addr = s->pending_address,
        .erase_len = s->page,
    };
    invalidate_range(s, trim.start_addr, trim.erase_len);
    esp_err_t err = s->source->ops->ioctl(s->source, ESP_BLOCKDEV_CMD_MARK_DELETED, &trim);
    if (err == ESP_OK) s->pending = false;
    return err;
}

static esp_err_t read_pages(esp_blockdev_handle_t dev, uint8_t *out, size_t capacity,
                             uint64_t address, size_t length)
{
    usbd_blockdev_t *s = dev->ctx;
    if ((!out && length) || capacity < length) return ESP_ERR_INVALID_ARG;
    size_t granule = s->device.geometry.read_size;
    if (address > s->device.geometry.disk_size || length > s->device.geometry.disk_size - address ||
        address % granule || length % granule) return ESP_ERR_INVALID_SIZE;
    for (size_t offset = 0; offset < length;) {
        uint64_t current = address + offset;
        uint64_t page_address = current - current % s->page;
        size_t within = (size_t)(current - page_address);
        size_t count = s->page - within;
        if (count > length - offset) count = length - offset;
        if (s->pending && page_address == s->pending_address) {
            memset(out + offset, 0xff, count);
            offset += count;
            continue;
        }
        if (s->clock == UINT64_MAX) invalidate_all(s);
        size_t hit = s->slots, victim = 0;
        for (size_t i = 0; i < s->slots; ++i) {
            if (s->entries[i].age && s->entries[i].address == page_address) {
                hit = i;
                break;
            }
            if (s->entries[i].age < s->entries[victim].age) victim = i;
        }
        if (hit < s->slots) {
            memcpy(out + offset, s->cache + hit * s->page + within, count);
            s->entries[hit].age = ++s->clock;
            offset += count;
            continue;
        }
        /* CTZ traversal needs only the first aligned pointer window. Other
         * short reads belong mostly to directory tags; filling their page
         * once avoids repeating a NAND load for every adjacent tiny field. */
        if (s->read_slice && within == 0 && count == granule) {
            bool full_page_required = false;
            esp_err_t err = s->read_slice(s->source, out + offset, current, count, &full_page_required);
            if (err != ESP_OK) return err;
            if (!full_page_required) {
                offset += count;
                continue;
            }
        }
        uint8_t *buffer = s->slots ? s->cache + victim * s->page : out + offset;
        if (s->slots) s->entries[victim].age = 0;
        esp_err_t err = s->source->ops->read(s->source, buffer, s->page, page_address, s->page);
        if (err != ESP_OK) return err;
        if (s->slots) {
            s->entries[victim] = (cache_entry_t){.address = page_address, .age = ++s->clock};
            memcpy(out + offset, buffer + within, count);
        }
        offset += count;
    }
    return ESP_OK;
}

static esp_err_t write_pages(esp_blockdev_handle_t dev, const uint8_t *data,
                              uint64_t address, size_t length)
{
    usbd_blockdev_t *s = dev->ctx;
    if (!data && length) return ESP_ERR_INVALID_ARG;
    if (!valid_range(s, address, length)) return ESP_ERR_INVALID_SIZE;
    for (size_t offset = 0; offset < length; offset += s->page) {
        uint64_t page_address = address + offset;
        if (s->pending && s->pending_address != page_address) {
            esp_err_t err = flush_pending(s);
            if (err != ESP_OK) return err;
        }
        /* Invalidate before forwarding, including failed/partial mutations.
         * Successful writes are deliberately not inserted into the read cache. */
        invalidate_range(s, page_address, s->page);
        esp_err_t err = s->source->ops->write(s->source, data + offset, page_address, s->page);
        if (err != ESP_OK) return err;
        if (s->pending && s->pending_address == page_address) s->pending = false;
    }
    return ESP_OK;
}

static esp_err_t erase_pages(esp_blockdev_handle_t dev, uint64_t address, size_t length)
{
    usbd_blockdev_t *s = dev->ctx;
    if (!valid_range(s, address, length)) return ESP_ERR_INVALID_SIZE;
    for (size_t offset = 0; offset < length; offset += s->page) {
        uint64_t page_address = address + offset;
        if (s->pending && s->pending_address != page_address) {
            esp_err_t err = flush_pending(s);
            if (err != ESP_OK) return err;
        }
        invalidate_range(s, page_address, s->page);
        s->pending_address = page_address;
        s->pending = true;
    }
    return ESP_OK;
}

static esp_err_t sync_pages(esp_blockdev_handle_t dev)
{
    usbd_blockdev_t *s = dev->ctx;
    /* Mutations already invalidate their pages. A successful persistence
     * barrier does not change clean logical data or require discarding it. */
    esp_err_t err = flush_pending(s);
    if (err == ESP_OK) err = s->source->ops->sync(s->source);
    if (err != ESP_OK) invalidate_all(s);
    return err;
}

static esp_err_t ioctl_pages(esp_blockdev_handle_t dev, const uint8_t command, void *args)
{
    usbd_blockdev_t *s = dev->ctx;
    if (command == ESP_BLOCKDEV_CMD_MARK_DELETED || command == ESP_BLOCKDEV_CMD_ERASE_CONTENTS) {
        const esp_blockdev_cmd_arg_erase_t *range = args;
        if (!range) return ESP_ERR_INVALID_ARG;
        if (!valid_range(s, range->start_addr, range->erase_len)) return ESP_ERR_INVALID_SIZE;
    }
    invalidate_all(s);
    esp_err_t err = flush_pending(s);
    return err == ESP_OK ? s->source->ops->ioctl(s->source, command, args) : err;
}

static esp_err_t release_pages(esp_blockdev_handle_t dev)
{
    usbd_blockdev_t *s = dev->ctx;
    esp_err_t err = sync_pages(dev);
    /* Pinned NAND release consumes the source on every result. The facade
     * likewise always consumes its handles; callers must never retry release. */
    esp_err_t released = s->source->ops->release(s->source);
    if (s->released_flag) *s->released_flag = true;
    heap_caps_free(s->cache);
    heap_caps_free(s->entries);
    heap_caps_free(s);
    return err == ESP_OK ? released : err;
}

static const esp_blockdev_ops_t OPS = {
    .read = read_pages, .write = write_pages, .erase = erase_pages,
    .sync = sync_pages, .ioctl = ioctl_pages, .release = release_pages,
};

esp_err_t usbd_storage_blockdev_enable_small_reads(esp_blockdev_handle_t dev,
                                                  usbd_blockdev_read_slice_fn read_slice,
                                                  size_t granule)
{
    if (!dev || dev->ops != &OPS || !read_slice || !granule || (granule & (granule - 1U))) {
        return ESP_ERR_INVALID_ARG;
    }
    usbd_blockdev_t *s = dev->ctx;
    if (granule > s->page || s->page % granule) return ESP_ERR_INVALID_SIZE;
    if (!s->slots) return ESP_ERR_NOT_SUPPORTED;
    invalidate_all(s);
    s->read_slice = read_slice;
    s->device.geometry.read_size = granule;
    s->device.geometry.recommended_read_size = granule;
    return ESP_OK;
}

void usbd_storage_blockdev_set_release_flag(esp_blockdev_handle_t dev, bool *released)
{
    if (!dev || dev->ops != &OPS) return;
    usbd_blockdev_t *s = dev->ctx;
    s->released_flag = released;
    if (released) *released = false;
}

esp_err_t usbd_storage_blockdev_wrap(esp_blockdev_handle_t source, size_t cache_bytes,
                                    esp_blockdev_handle_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = NULL;
    if (!source || !source->ops || !source->ops->read || !source->ops->write ||
        !source->ops->sync || !source->ops->ioctl || !source->ops->release ||
        !source->geometry.read_size || source->geometry.read_size != source->geometry.write_size ||
        source->geometry.read_size != source->geometry.erase_size || !source->geometry.disk_size ||
        source->geometry.disk_size % source->geometry.read_size || cache_bytes > MAX_CACHE_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    if (source->device_flags.read_only || source->device_flags.erase_before_write ||
        source->device_flags.and_type_write || !source->device_flags.default_val_after_erase) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    usbd_blockdev_t *s = heap_caps_malloc(sizeof(*s), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s) return ESP_ERR_NO_MEM;
    memset(s, 0, sizeof(*s));
    s->source = source;
    s->page = source->geometry.read_size;
    s->slots = cache_bytes / s->page;
    if (s->slots) {
        s->entries = heap_caps_malloc(s->slots * sizeof(*s->entries), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        s->cache = heap_caps_malloc(s->slots * s->page, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s->entries || !s->cache) {
            heap_caps_free(s->entries);
            heap_caps_free(s->cache);
            s->entries = NULL;
            s->cache = NULL;
            s->slots = 0;
        } else {
            memset(s->entries, 0, s->slots * sizeof(*s->entries));
        }
    }
    s->device = *source;
    s->device.ctx = s;
    s->device.ops = &OPS;
    *out = &s->device;
    return ESP_OK;
}
