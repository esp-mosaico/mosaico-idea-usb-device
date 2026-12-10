// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_metadata.h"
#include <stddef.h>
#define nand_read __wrap_nand_read
#define nand_prog __wrap_nand_prog
#define nand_copy __wrap_nand_copy
#define nand_erase_block __wrap_nand_erase_block
#define nand_erase_chip __wrap_nand_erase_chip
#define nand_mark_bad __wrap_nand_mark_bad
#include "nand_impl.h"
#undef nand_read
#undef nand_prog
#undef nand_copy
#undef nand_erase_block
#undef nand_erase_chip
#undef nand_mark_bad
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PAGE 2048U
#define PAGES 512U
static spi_nand_flash_device_t devices[3];
static uint8_t media[3][PAGES][PAGE];
static unsigned reads;
static size_t last_offset, last_length;
static bool fail_read, fail_mutation;
static nand_ecc_status_t next_ecc;
int usbd_test_fail_allocation, usbd_test_allocations;

static unsigned index_of(spi_nand_flash_device_t *dev)
{
    assert(dev >= devices && dev < devices + 3);
    return (unsigned)(dev - devices);
}

esp_err_t __real_nand_read(spi_nand_flash_device_t *dev, uint32_t page, size_t offset,
                            size_t length, uint8_t *out)
{
    ++reads;
    last_offset = offset;
    last_length = length;
    if (!out || page >= PAGES || offset > PAGE || length > PAGE - offset) return ESP_ERR_INVALID_ARG;
    dev->chip.ecc_data.ecc_corrected_bits_status = next_ecc;
    if (fail_read) {
        memset(out, 0x13, length < 64 ? length : 64);
        return ESP_FAIL;
    }
    memcpy(out, media[index_of(dev)][page] + offset, length);
    return ESP_OK;
}

esp_err_t __real_nand_prog(spi_nand_flash_device_t *dev, uint32_t page, const uint8_t *in)
{
    assert(page < PAGES);
    memcpy(media[index_of(dev)][page], in, fail_mutation ? 64 : PAGE);
    return fail_mutation ? ESP_FAIL : ESP_OK;
}

esp_err_t __real_nand_copy(spi_nand_flash_device_t *dev, uint32_t from, uint32_t to)
{
    return __real_nand_prog(dev, to, media[index_of(dev)][from]);
}

esp_err_t __real_nand_erase_block(spi_nand_flash_device_t *dev, uint32_t block)
{
    assert(block < PAGES / 4U);
    for (unsigned p = block * 4; p < block * 4 + 4; ++p) {
        memset(media[index_of(dev)][p], 0xff, fail_mutation ? 64 : PAGE);
    }
    return fail_mutation ? ESP_FAIL : ESP_OK;
}

esp_err_t __real_nand_mark_bad(spi_nand_flash_device_t *dev, uint32_t block)
{
    return __real_nand_erase_block(dev, block);
}

esp_err_t __real_nand_erase_chip(spi_nand_flash_device_t *dev)
{
    for (unsigned b = 0; b < PAGES / 4U; ++b) (void)__real_nand_erase_block(dev, b);
    return fail_mutation ? ESP_FAIL : ESP_OK;
}

static void check_at(unsigned dev, unsigned page, unsigned offset)
{
    uint8_t out[132];
    assert(__wrap_nand_read(devices + dev, page, offset, sizeof(out), out) == ESP_OK);
    assert(!memcmp(out, media[dev][page] + offset, sizeof(out)));
}

static void check(unsigned dev, unsigned page)
{
    check_at(dev, page, 20);
}

/* Select a collision fixture for the production hash, so a failed fill must
 * replace a known valid LRU victim rather than an unused cache slot. */
static unsigned fixture_set(unsigned page)
{
    uint32_t x = page ^ (uint32_t)((uintptr_t)devices >> 3);
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x & 63U;
}

static void failed_fill_victim(void)
{
    unsigned bins[64][5], counts[64] = {0}, selected = 64;
    for (unsigned page = 0; page < PAGES; ++page) {
        unsigned set = fixture_set(page);
        bins[set][counts[set]++] = page;
        if (counts[set] == 5) {
            selected = set;
            break;
        }
    }
    assert(selected < 64);
    usbd_storage_metadata_reset();
    for (unsigned i = 0; i < 4; ++i) check(0, bins[selected][i]);
    fail_read = true;
    uint8_t out[132];
    assert(__wrap_nand_read(devices, bins[selected][4], 20, sizeof(out), out) == ESP_FAIL);
    fail_read = false;
    unsigned before = reads;
    check(0, bins[selected][0]);
    assert(reads == before + 1); /* Failed fill invalidated its former victim. */
}

int main(void)
{
    for (unsigned d = 0; d < 3; ++d) {
        devices[d].config.device_handle = (void *)(uintptr_t)(d == 2 ? 2 : 1);
        devices[d].chip.page_size = PAGE;
        devices[d].chip.num_blocks = PAGES / 4U;
        devices[d].chip.log2_ppb = 2;
        devices[d].chip.ecc_data.ecc_data_refresh_threshold = 4;
        for (unsigned p = 0; p < PAGES; ++p) {
            for (unsigned i = 0; i < PAGE; ++i) media[d][p][i] = (uint8_t)(d * 71U + p * 3U + i * 17U);
        }
    }
    uint8_t out[PAGE], data[PAGE];
    memset(data, 0x39, sizeof(data));
    usbd_storage_metadata_begin((void *)1);
    check(0, 1);
    assert(last_offset == 0 && last_length == PAGE);
    unsigned before = reads;
    check_at(0, 1, 152);
    check_at(0, 1, PAGE - 132);
    assert(reads == before); /* Neighboring Dhara records share the loaded page. */
    devices[0].chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_NOT_CORRECTED;
    check(0, 1);
    assert(reads == before && devices[0].chip.ecc_data.ecc_corrected_bits_status == NAND_ECC_OK);
    assert(devices[0].chip.ecc_data.ecc_data_refresh_threshold == 4);
    check(1, 1); /* Same SPI, different device key. */
    assert(reads == before + 1);
    check(2, 1); check(2, 1); /* Unrelated SPI always passes through. */
    assert(reads == before + 3);
    devices[0].chip.page_size = 4096; /* Unsupported geometry must preserve raw IO. */
    before = reads;
    check(0, 1); check(0, 1);
    assert(reads == before + 2 && last_offset == 20 && last_length == 132);
    devices[0].chip.page_size = PAGE;
    assert(__wrap_nand_read(devices, 1, 20, 131, out) == ESP_OK);
    assert(__wrap_nand_read(devices, 1, 20, PAGE - 20, out) == ESP_OK);
    assert(__wrap_nand_read(devices, 1, PAGE - 131, 132, out) == ESP_ERR_INVALID_ARG);
    assert(__wrap_nand_read(devices, PAGES, 20, 132, out) == ESP_ERR_INVALID_ARG);
    assert(__wrap_nand_read(devices, 1, 20, 132, NULL) == ESP_ERR_INVALID_ARG);
    before = reads;
    next_ecc = NAND_ECC_1_TO_3_BITS_CORRECTED;
    check(0, 2); check(0, 2);
    assert(reads == before + 2 && devices[0].chip.ecc_data.ecc_corrected_bits_status == next_ecc);
    next_ecc = NAND_ECC_OK;
    fail_read = true;
    assert(__wrap_nand_read(devices, 3, 20, 132, out) == ESP_FAIL);
    fail_read = false;
    check(0, 3);
    check(0, 1);
    fail_mutation = true;
    assert(__wrap_nand_prog(devices, 1, data) == ESP_FAIL);
    before = reads; check(0, 1); assert(reads == before + 1);
    check(0, 4);
    assert(__wrap_nand_copy(devices, 1, 4) == ESP_FAIL);
    before = reads; check(0, 4); assert(reads == before + 1);
    check(0, 5); check(0, 6);
    assert(__wrap_nand_erase_block(devices, 1) == ESP_FAIL);
    before = reads; check(0, 5); check(0, 6); assert(reads == before + 2);
    check(0, 8);
    assert(__wrap_nand_mark_bad(devices, 2) == ESP_FAIL);
    before = reads; check(0, 8); assert(reads == before + 1);
    assert(__wrap_nand_erase_chip(devices) == ESP_FAIL);
    before = reads; check(0, 1); assert(reads == before + 1);
    fail_mutation = false;
    assert(__wrap_nand_prog(devices, 1, data) == ESP_OK);
    check(0, 1);
    assert(__wrap_nand_copy(devices, 1, 4) == ESP_OK);
    check(0, 4);
    assert(__wrap_nand_erase_block(devices, 1) == ESP_OK);
    check(0, 4);
    assert(__wrap_nand_mark_bad(devices, 2) == ESP_OK);
    check(0, 8);
    assert(__wrap_nand_erase_chip(devices) == ESP_OK);
    check(0, 1);
    before = reads;
    assert(__wrap_nand_prog(devices + 2, 1, data) == ESP_OK);
    check(0, 1);
    assert(reads == before); /* Unrelated mutation did not touch this cache. */
    usbd_storage_metadata_stats_t stats;
    usbd_storage_metadata_get(&stats);
    assert(stats.hits && stats.misses && stats.skipped_ecc == 2 && stats.invalidated);
    usbd_storage_metadata_reset();
    before = reads; check(0, 1); assert(reads == before + 1);
    usbd_storage_metadata_end();
    assert(usbd_test_allocations == 0);
    usbd_storage_metadata_begin((void *)1);
    failed_fill_victim();
    usbd_storage_metadata_end();
    media[0][1][20] ^= 1;
    usbd_storage_metadata_begin((void *)1);
    before = reads; check(0, 1); assert(reads == before + 1);
    usbd_storage_metadata_end();
    usbd_test_fail_allocation = 1;
    usbd_storage_metadata_begin((void *)1);
    usbd_test_fail_allocation = 0;
    before = reads; check(0, 1); check(0, 1); assert(reads == before + 2);
    assert(last_offset == 20 && last_length == 132);
    usbd_storage_metadata_end();
    assert(usbd_test_allocations == 0);
    puts("PORT raw metadata cache: ECC, mutation failures, bounds, ownership and lifecycle passed");
    return 0;
}
