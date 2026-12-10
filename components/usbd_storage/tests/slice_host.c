// SPDX-License-Identifier: Apache-2.0
// Actual generated-driver helper with pinned private types and deterministic IO spies.
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nand.h"
#include "dhara/map.h"
#include "dhara/error.h"
#include "slice_types.inc"

typedef int BaseType_t;
typedef unsigned TickType_t;
#define pdTRUE 1
#define portMAX_DELAY UINT_MAX

#define PAGE 2048U
#define RAW_PAGES 128U
#define LOGICAL_PAGES 8U
static spi_nand_flash_device_t device;
static spi_nand_flash_dhara_priv_data_t private_state;
static esp_blockdev_t raw, volume;
static uint8_t media[RAW_PAGES][PAGE];
static int mutex_token;
static unsigned checks, depth, takes, gives, maps, reads, public_reads, refresh_writes;
static dhara_sector_t logical_seen;
static dhara_page_t mapped_page = 99;
static dhara_error_t map_error;
static esp_err_t read_error;
static nand_ecc_status_t read_ecc;
static uint64_t read_address;
static size_t read_length;

#define CHECK(c) do { ++checks; if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); assert(c); } } while (0)

static BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t timeout)
{
    CHECK(mutex == device.mutex && mutex == &mutex_token && timeout == portMAX_DELAY && depth == 0);
    ++takes;
    depth = 1;
    return pdTRUE;
}

static BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex)
{
    CHECK(mutex == device.mutex && depth == 1);
    ++gives;
    depth = 0;
    return pdTRUE;
}

int dhara_map_find(struct dhara_map *map, dhara_sector_t logical,
                   dhara_page_t *physical, dhara_error_t *error)
{
    CHECK(map == &private_state.dhara_map && depth == 1 && physical && error);
    ++maps;
    logical_seen = logical;
    if (map_error != DHARA_E_NONE) {
        *error = map_error;
        return -1;
    }
    *physical = mapped_page;
    return 0;
}

static esp_err_t read_raw(esp_blockdev_handle_t source, uint8_t *out, size_t capacity,
                           uint64_t address, size_t length)
{
    CHECK(source == &raw && source->ctx == &device && depth == 1 && out && capacity == length);
    CHECK(address <= sizeof(media) && length <= sizeof(media) - address);
    CHECK(address % PAGE + length <= PAGE);
    ++reads;
    read_address = address;
    read_length = length;
    device.chip.ecc_data.ecc_corrected_bits_status = read_ecc;
    if (read_error != ESP_OK) return read_error;
    memcpy(out, (const uint8_t *)media + address, length);
    return ESP_OK;
}

esp_err_t spi_nand_flash_read_page(spi_nand_flash_device_t *dev, uint8_t *out, uint32_t logical)
{
    (void)dev; (void)out; (void)logical;
    ++public_reads;
    return ESP_FAIL;
}

static esp_err_t public_read(spi_nand_flash_device_t *dev, uint8_t *out, uint32_t logical)
{
    return spi_nand_flash_read_page(dev, out, logical);
}

static esp_err_t refresh_write(spi_nand_flash_device_t *dev, const uint8_t *data, uint32_t logical)
{
    (void)dev; (void)data; (void)logical;
    ++refresh_writes;
    return ESP_FAIL;
}

#include "usbd_storage_nand_slice_impl.h"

static const esp_blockdev_ops_t raw_ops = {.read = read_raw};
static const spi_nand_ops public_ops = {.read = public_read, .write = refresh_write};

static void reset(void)
{
    CHECK(depth == 0);
    memset(&device, 0, sizeof(device));
    memset(&private_state, 0, sizeof(private_state));
    raw = (esp_blockdev_t){.ctx = &device, .ops = &raw_ops,
        .geometry = {.disk_size = sizeof(media), .read_size = PAGE, .write_size = PAGE, .erase_size = 4 * PAGE}};
    volume = (esp_blockdev_t){.ctx = &raw,
        .geometry = {.disk_size = LOGICAL_PAGES * PAGE, .read_size = PAGE, .write_size = PAGE, .erase_size = PAGE}};
    device.ops_priv_data = &private_state;
    device.mutex = &mutex_token;
    device.ops = &public_ops;
    device.chip.page_size = PAGE;
    device.chip.log2_page_size = 11;
    device.chip.log2_ppb = 2;
    device.chip.num_blocks = RAW_PAGES / 4;
    device.chip.ecc_data.ecc_data_refresh_threshold = 4;
    private_state.bdl_handle = &raw;
    private_state.parent_handle = &device;
    takes = gives = maps = reads = public_reads = refresh_writes = 0;
    logical_seen = UINT32_MAX;
    mapped_page = 99;
    map_error = DHARA_E_NONE;
    read_error = ESP_OK;
    read_ecc = NAND_ECC_OK;
    read_address = UINT64_MAX;
    read_length = 0;
}

static void released(unsigned expected_maps, unsigned expected_reads)
{
    CHECK(depth == 0 && takes == gives && maps == expected_maps && reads == expected_reads);
    CHECK(public_reads == 0 && refresh_writes == 0);
}

static void rejected(esp_blockdev_handle_t source, uint8_t *out, uint64_t address,
                       size_t length, bool *full)
{
    CHECK(usbd_nand_read_slice(source, out, address, length, full) != ESP_OK);
    released(0, 0);
}

int main(void)
{
    for (unsigned page = 0; page < RAW_PAGES; ++page) {
        for (unsigned i = 0; i < PAGE; ++i) media[page][i] = (uint8_t)(page * 7U + i * 13U);
    }
    uint8_t out[PAGE + 16];
    bool full = true;

    reset(); memset(out, 0x61, sizeof(out));
    CHECK(usbd_nand_read_slice(&volume, out + 8, 3 * PAGE + 17, 132, &full) == ESP_OK);
    CHECK(!full && logical_seen == 3 && read_address == 99 * PAGE + 17 && read_length == 132);
    CHECK(!memcmp(out + 8, media[99] + 17, 132) && out[7] == 0x61 && out[140] == 0x61);
    CHECK(takes == 1 && gives == 1); released(1, 1);

    reset(); full = true;
    CHECK(usbd_nand_read_slice(&volume, out, LOGICAL_PAGES * PAGE - 1, 1, &full) == ESP_OK);
    CHECK(!full && logical_seen == LOGICAL_PAGES - 1 && read_address == 100 * PAGE - 1 && out[0] == media[99][PAGE - 1]);
    released(1, 1);

    reset(); memset(out, 0x61, sizeof(out)); full = true;
    device.chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_NOT_CORRECTED;
    map_error = DHARA_E_NOT_FOUND;
    CHECK(usbd_nand_read_slice(&volume, out + 8, PAGE + 71, 132, &full) == ESP_OK);
    for (unsigned i = 8; i < 140; ++i) CHECK(out[i] == 0xff);
    CHECK(out[7] == 0x61 && out[140] == 0x61 && !full);
    CHECK(device.chip.ecc_data.ecc_corrected_bits_status == NAND_ECC_OK);
    CHECK(takes == 1 && gives == 1); released(1, 0);

    const nand_ecc_status_t statuses[] = {NAND_ECC_1_TO_3_BITS_CORRECTED, NAND_ECC_4_TO_6_BITS_CORRECTED,
        NAND_ECC_7_8_BITS_CORRECTED, NAND_ECC_NOT_CORRECTED, NAND_ECC_MAX};
    for (unsigned i = 0; i < sizeof(statuses) / sizeof(statuses[0]); ++i) {
        reset(); full = false; read_ecc = statuses[i];
        CHECK(usbd_nand_read_slice(&volume, out, 2 * PAGE + 512, 512, &full) == ESP_OK);
        CHECK(full && device.chip.ecc_data.ecc_corrected_bits_status == statuses[i]);
        CHECK(!memcmp(out, media[99] + 512, 512)); released(1, 1);
    }

    reset(); map_error = DHARA_E_ECC; full = false;
    CHECK(usbd_nand_read_slice(&volume, out, PAGE + 8, 32, &full) == ESP_ERR_FLASH_BASE + DHARA_E_ECC);
    CHECK(!full && takes == 1 && gives == 1); released(1, 0);
    reset(); map_error = DHARA_E_CORRUPT_MAP;
    CHECK(usbd_nand_read_slice(&volume, out, PAGE + 8, 32, &full) == ESP_ERR_FLASH_BASE + DHARA_E_CORRUPT_MAP);
    released(1, 0);
    reset(); read_error = ESP_ERR_TIMEOUT; read_ecc = NAND_ECC_NOT_CORRECTED; full = false;
    CHECK(usbd_nand_read_slice(&volume, out, PAGE + 8, 32, &full) == ESP_ERR_TIMEOUT);
    CHECK(!full && takes == 1 && gives == 1); released(1, 1);

    reset(); rejected(NULL, out, 0, 1, &full);
    reset(); rejected(&volume, NULL, 0, 1, &full);
    reset(); rejected(&volume, out, 0, 1, NULL);
    reset(); rejected(&volume, out, PAGE - 1, 2, &full);
    reset(); rejected(&volume, out, LOGICAL_PAGES * PAGE, 1, &full);
    reset(); rejected(&volume, out, LOGICAL_PAGES * PAGE - 1, 2, &full);
    reset(); rejected(&volume, out, UINT64_MAX, 1, &full);
    reset(); rejected(&volume, out, 1, SIZE_MAX, &full);
    reset(); volume.geometry.disk_size = UINT64_MAX;
    rejected(&volume, out, UINT64_MAX - 1, 4, &full);
    reset(); volume.geometry.disk_size = UINT64_MAX;
    rejected(&volume, out, ((uint64_t)UINT32_MAX + 1) * PAGE, 1, &full);
    reset(); volume.geometry.read_size = 0; rejected(&volume, out, 0, 1, &full);
    reset(); volume.ctx = NULL; rejected(&volume, out, 0, 1, &full);
    reset(); raw.ctx = NULL; rejected(&volume, out, 0, 1, &full);
    reset(); raw.ops = NULL; rejected(&volume, out, 0, 1, &full);
    reset(); const esp_blockdev_ops_t empty = {0}; raw.ops = &empty; rejected(&volume, out, 0, 1, &full);
    reset(); device.ops_priv_data = NULL; rejected(&volume, out, 0, 1, &full);
    reset(); device.mutex = NULL; rejected(&volume, out, 0, 1, &full);
    reset(); device.chip.page_size = PAGE / 2; rejected(&volume, out, 0, 1, &full);

    reset(); full = true;
    CHECK(usbd_nand_read_slice(&volume, NULL, LOGICAL_PAGES * PAGE, 0, &full) == ESP_OK && !full);
    CHECK(!takes && !gives); released(0, 0);
    printf("PASS actual NAND slice translation, missing-map ECC, fallback flag, errors, bounds and mutex ownership (%u checks)\n", checks);
    return 0;
}
