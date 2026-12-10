// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_metadata.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "nand_impl.h"

/* Exact-pinned Dhara 1.1.0 journal metadata size. Data pages and marker reads
 * always reach the driver, retaining their original ECC/refresh behavior. */
#define META_BYTES 132U
#define CACHE_PAGE_BYTES 2048U
#define CACHE_SETS 64U
#define CACHE_WAYS 4U
#define CACHE_ENTRIES (CACHE_SETS * CACHE_WAYS)

typedef struct {
    spi_nand_flash_device_t *dev;
    uint32_t page;
    uint32_t age;
    uint8_t data[CACHE_PAGE_BYTES];
} metadata_entry_t;

static metadata_entry_t *entries;
static uint32_t clock_value;
static _Atomic(spi_device_handle_t) owned_spi;
static atomic_uint hits, misses, skipped_ecc, invalidated;

esp_err_t __real_nand_read(spi_nand_flash_device_t *, uint32_t, size_t, size_t, uint8_t *);
esp_err_t __real_nand_prog(spi_nand_flash_device_t *, uint32_t, const uint8_t *);
esp_err_t __real_nand_erase_block(spi_nand_flash_device_t *, uint32_t);
esp_err_t __real_nand_erase_chip(spi_nand_flash_device_t *);
esp_err_t __real_nand_copy(spi_nand_flash_device_t *, uint32_t, uint32_t);
esp_err_t __real_nand_mark_bad(spi_nand_flash_device_t *, uint32_t);

void usbd_storage_metadata_reset(void)
{
    if (entries) memset(entries, 0, CACHE_ENTRIES * sizeof(*entries));
    clock_value = 0;
}

void usbd_storage_metadata_clear_stats(void)
{
    atomic_store(&hits, 0);
    atomic_store(&misses, 0);
    atomic_store(&skipped_ecc, 0);
    atomic_store(&invalidated, 0);
}

void usbd_storage_metadata_end(void)
{
    atomic_store_explicit(&owned_spi, NULL, memory_order_release);
    heap_caps_free(entries);
    entries = NULL;
    clock_value = 0;
}

void usbd_storage_metadata_begin(spi_device_handle_t spi)
{
    usbd_storage_metadata_end();
    atomic_store(&hits, 0);
    atomic_store(&misses, 0);
    atomic_store(&skipped_ecc, 0);
    atomic_store(&invalidated, 0);
    if (!spi) return;
    entries = heap_caps_malloc(CACHE_ENTRIES * sizeof(*entries), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    usbd_storage_metadata_reset();
    atomic_store_explicit(&owned_spi, spi, memory_order_release);
}

void usbd_storage_metadata_get(usbd_storage_metadata_stats_t *out)
{
    if (!out) return;
    *out = (usbd_storage_metadata_stats_t){
        .hits = atomic_load_explicit(&hits, memory_order_relaxed),
        .misses = atomic_load_explicit(&misses, memory_order_relaxed),
        .skipped_ecc = atomic_load_explicit(&skipped_ecc, memory_order_relaxed),
        .invalidated = atomic_load_explicit(&invalidated, memory_order_relaxed),
    };
}

static bool owned(spi_nand_flash_device_t *dev)
{
    spi_device_handle_t spi = atomic_load_explicit(&owned_spi, memory_order_acquire);
    return dev && spi && dev->config.device_handle == spi;
}

static bool metadata_read(spi_nand_flash_device_t *dev, uint32_t page,
                           size_t offset, size_t length, const uint8_t *data)
{
    if (!owned(dev) || length != META_BYTES || !data || dev->chip.page_size != CACHE_PAGE_BYTES ||
        dev->chip.log2_ppb >= 32 ||
        offset > UINT16_MAX || offset > dev->chip.page_size || length > dev->chip.page_size - offset) {
        return false;
    }
    return page < (uint64_t)dev->chip.num_blocks << dev->chip.log2_ppb;
}

static unsigned cache_set(spi_nand_flash_device_t *dev, uint32_t page)
{
    /* Avalanche the high page bits: checkpoint pages/metadata offsets have
     * aligned low bits, which would otherwise concentrate in a few sets. */
    uint32_t x = page ^ (uint32_t)((uintptr_t)dev >> 3);
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x & (CACHE_SETS - 1U);
}

static void invalidate_pages(spi_nand_flash_device_t *dev, uint64_t first, uint64_t count)
{
    if (!entries || !owned(dev)) return;
    for (unsigned i = 0; i < CACHE_ENTRIES; ++i) {
        metadata_entry_t *e = entries + i;
        if (e->age && e->dev == dev && e->page >= first && (uint64_t)e->page - first < count) {
            e->age = 0;
            atomic_fetch_add_explicit(&invalidated, 1, memory_order_relaxed);
        }
    }
}

static void invalidate_block(spi_nand_flash_device_t *dev, uint32_t block)
{
    if (!owned(dev)) return;
    if (dev->chip.log2_ppb < 32) {
        uint64_t count = 1ULL << dev->chip.log2_ppb;
        invalidate_pages(dev, (uint64_t)block * count, count);
    } else {
        invalidate_pages(dev, 0, 1ULL << 32);
    }
}

esp_err_t __wrap_nand_read(spi_nand_flash_device_t *dev, uint32_t page, size_t offset,
                            size_t length, uint8_t *data)
{
    if (!metadata_read(dev, page, offset, length, data)) {
        return __real_nand_read(dev, page, offset, length, data);
    }
    metadata_entry_t *victim = NULL;
    if (entries) {
        if (clock_value == UINT32_MAX) usbd_storage_metadata_reset();
        metadata_entry_t *set = entries + cache_set(dev, page) * CACHE_WAYS;
        victim = set;
        for (unsigned i = 0; i < CACHE_WAYS; ++i) {
            metadata_entry_t *e = set + i;
            if (e->age && e->dev == dev && e->page == page) {
                memcpy(data, e->data + offset, META_BYTES);
                e->age = ++clock_value;
                /* Only ECC_OK reads enter the cache. Do not leak a stale ECC
                 * class from a preceding marker/data read into this result. */
                dev->chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_OK;
                atomic_fetch_add_explicit(&hits, 1, memory_order_relaxed);
                return ESP_OK;
            }
            if (e->age < victim->age) victim = e;
        }
    }
    atomic_fetch_add_explicit(&misses, 1, memory_order_relaxed);
    /* Adjacent metadata slots share one physical NAND page. Fetch it once;
     * repeated command/wait/ECC cycles cost far more than the extra payload.
     * Invalidate before filling so a partial failed read cannot retain an old
     * tag over overwritten cache data. Allocation fallback keeps exact reads. */
    if (victim) victim->age = 0;
    esp_err_t err = victim ? __real_nand_read(dev, page, 0, CACHE_PAGE_BYTES, victim->data) :
                            __real_nand_read(dev, page, offset, length, data);
    if (err != ESP_OK) return err;
    if (victim) memcpy(data, victim->data + offset, META_BYTES);
    if (dev->chip.ecc_data.ecc_corrected_bits_status != NAND_ECC_OK) {
        atomic_fetch_add_explicit(&skipped_ecc, 1, memory_order_relaxed);
        return ESP_OK;
    }
    if (victim) {
        victim->dev = dev;
        victim->page = page;
        victim->age = ++clock_value;
    }
    return ESP_OK;
}

esp_err_t __wrap_nand_prog(spi_nand_flash_device_t *dev, uint32_t page, const uint8_t *data)
{
    invalidate_pages(dev, page, 1);
    return __real_nand_prog(dev, page, data);
}

esp_err_t __wrap_nand_copy(spi_nand_flash_device_t *dev, uint32_t from, uint32_t to)
{
    invalidate_pages(dev, to, 1);
    return __real_nand_copy(dev, from, to);
}

esp_err_t __wrap_nand_erase_block(spi_nand_flash_device_t *dev, uint32_t block)
{
    invalidate_block(dev, block);
    return __real_nand_erase_block(dev, block);
}

esp_err_t __wrap_nand_erase_chip(spi_nand_flash_device_t *dev)
{
    invalidate_pages(dev, 0, 1ULL << 32);
    return __real_nand_erase_chip(dev);
}

esp_err_t __wrap_nand_mark_bad(spi_nand_flash_device_t *dev, uint32_t block)
{
    invalidate_block(dev, block);
    return __real_nand_mark_bad(dev, block);
}
