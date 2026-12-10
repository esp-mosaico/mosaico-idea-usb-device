// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_nand.h"
#include "usbd_storage_blockdev.h"
#include "usbd_storage_metadata.h"
#include "usbd_storage_nand_slice.h"

#include <limits.h>
#include <stdatomic.h>
#include <string.h>
#include "bsp/esp_mosaico.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "spi_nand_flash.h"

#define ESP_LITTLEFS_RAW_API
#include "lfs.h"

static const char *TAG = "usbd_storage";

static _Atomic(spi_device_handle_t) observed_spi;
static portMUX_TYPE profile_mux = portMUX_INITIALIZER_UNLOCKED;
static usbd_nand_profile_t profile;

void usbd_nand_profile_reset(void)
{
    usbd_storage_metadata_reset();
    usbd_storage_metadata_clear_stats();
    taskENTER_CRITICAL(&profile_mux);
    memset(&profile, 0, sizeof(profile));
    taskEXIT_CRITICAL(&profile_mux);
}

void usbd_nand_profile_get(usbd_nand_profile_t *out)
{
    taskENTER_CRITICAL(&profile_mux);
    *out = profile;
    taskEXIT_CRITICAL(&profile_mux);
    usbd_storage_metadata_stats_t stats;
    usbd_storage_metadata_get(&stats);
    out->metadata_hits = stats.hits;
    out->metadata_misses = stats.misses;
    out->metadata_skipped_ecc = stats.skipped_ecc;
}

esp_err_t __real_spi_device_transmit(spi_device_handle_t spi, spi_transaction_t *transaction);
esp_err_t __wrap_spi_device_transmit(spi_device_handle_t spi, spi_transaction_t *transaction)
{
    bool watched = spi && transaction && spi == atomic_load(&observed_spi);
    int64_t began = watched ? esp_timer_get_time() : 0;
    /* The driver's mutex serializes NAND commands. Only command-only page
     * loads and one-byte READY queries use polling; data/program/erase retain
     * interrupt/DMA completion and the driver's existing BUSY/ECC handling. */
    bool short_read = watched && transaction && transaction->length == 0 &&
        ((transaction->cmd == 0x13 && transaction->rxlength == 0) ||
         (transaction->cmd == 0x0f && transaction->addr == 0xc0 && transaction->rxlength == 8));
    esp_err_t err = short_read ? spi_device_polling_transmit(spi, transaction) :
                                __real_spi_device_transmit(spi, transaction);
    if (watched) {
        uint64_t elapsed = (uint64_t)(esp_timer_get_time() - began);
        taskENTER_CRITICAL(&profile_mux);
        profile.calls++;
        profile.spi_us += elapsed;
        profile.errors += err != ESP_OK;
        switch (transaction->cmd) {
        case 0x13: profile.page_reads++; break;
        case 0x10: profile.programs++; break;
        case 0xd8: profile.erases++; break;
        case 0x0f: profile.status_reads++; break;
        default: break;
        }
        taskEXIT_CRITICAL(&profile_mux);
    }
    return err;
}

#define NAND_CMD_GET_FEATURE 0x0f
#define NAND_CMD_SET_FEATURE 0x1f
#define NAND_CMD_READ_ID 0x9f
#define NAND_FEATURE_CONFIG 0xb0

static esp_err_t release_pin(gpio_num_t pin)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_set_level(pin, 1), TAG, "preload NAND control pin");
    ESP_RETURN_ON_ERROR(gpio_config(&config), TAG, "configure NAND control pin");
    return gpio_set_level(pin, 1);
}

static esp_err_t nand_feature(spi_device_handle_t spi, uint8_t command, uint8_t address,
                              bool write, uint8_t *value)
{
    spi_transaction_ext_t t = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_DUMMY |
                     (write ? SPI_TRANS_USE_TXDATA : SPI_TRANS_USE_RXDATA),
            .length = write ? 8 : 0,
            .rxlength = write ? 0 : 8,
            .addr = address,
            .cmd = command,
        },
        .address_bits = 8,
        .command_bits = 8,
    };
    if (write) t.base.tx_data[0] = *value;
    esp_err_t err = spi_device_transmit(spi, (spi_transaction_t *)&t);
    if (!write && err == ESP_OK) *value = t.base.rx_data[0];
    return err;
}

static esp_err_t enable_quad_mode(spi_device_handle_t spi)
{
    uint8_t maker = 0;
    ESP_RETURN_ON_ERROR(nand_feature(spi, NAND_CMD_READ_ID, 0, false, &maker), TAG, "NAND ID");
    switch (maker) {
    case 0xef: /* Winbond */
    case 0x2c: /* Micron */
        return ESP_OK;
    case 0x52: case 0xc8: case 0xba: case 0x0b: case 0xa1: case 0xc2:
        break;
    default:
        ESP_LOGE(TAG, "Unsupported NAND maker 0x%02x", maker);
        return ESP_ERR_INVALID_RESPONSE;
    }
    uint8_t config = 0;
    ESP_RETURN_ON_ERROR(nand_feature(spi, NAND_CMD_GET_FEATURE, NAND_FEATURE_CONFIG, false, &config),
                        TAG, "read NAND configuration");
    if (!(config & 1U)) {
        uint8_t enabled = config | 1U;
        ESP_RETURN_ON_ERROR(nand_feature(spi, NAND_CMD_SET_FEATURE, NAND_FEATURE_CONFIG, true, &enabled),
                            TAG, "set NAND QE");
        ESP_RETURN_ON_ERROR(nand_feature(spi, NAND_CMD_GET_FEATURE, NAND_FEATURE_CONFIG, false, &config),
                            TAG, "verify NAND QE");
        ESP_RETURN_ON_FALSE(config & 1U, ESP_ERR_INVALID_RESPONSE, TAG, "NAND QE did not latch");
    }
    return ESP_OK;
}

esp_err_t usbd_nand_close(usbd_nand_t *nand)
{
    if (!nand) return ESP_ERR_INVALID_ARG;
    esp_err_t first = ESP_OK;
    if (nand->mounted) {
        /* esp_vfs_littlefs_unregister_blockdev discards release_pages()'s sync
         * error; flush explicitly first so durability failures surface to callers. */
        if (nand->blockdev && nand->blockdev->ops && nand->blockdev->ops->sync) {
            first = nand->blockdev->ops->sync(nand->blockdev);
        }
        /* Unregister releases the BDL. Never tear down a bus still owned by VFS. */
        esp_err_t err = esp_vfs_littlefs_unregister_blockdev(nand->blockdev);
        if (err != ESP_OK) return first == ESP_OK ? err : first;
        nand->mounted = false;
        nand->blockdev = NULL;
    }
    if (nand->blockdev) {
        /* spi_nand_flash 1.4.4 consumes both BDL handles on every release,
         * including an error from Linux emulator deinit. Never retry a handle. */
        esp_err_t err = nand->blockdev->ops->release(nand->blockdev);
        if (first == ESP_OK) first = err;
        nand->blockdev = NULL;
    }
    if (nand->spi) {
        usbd_storage_metadata_end();
        esp_err_t err = spi_bus_remove_device(nand->spi);
        if (err != ESP_OK) return first == ESP_OK ? err : first;
        atomic_store(&observed_spi, NULL);
        nand->spi = NULL;
    }
    if (nand->bus_initialized) {
        esp_err_t err = spi_bus_free(BSP_NAND_SPI_HOST);
        if (err != ESP_OK) return first == ESP_OK ? err : first;
        nand->bus_initialized = false;
    }
    return first;
}

static int probe_read(const struct lfs_config *config, lfs_block_t block, lfs_off_t offset,
                      void *buffer, lfs_size_t size)
{
    esp_blockdev_handle_t source = config->context;
    uint64_t address = (uint64_t)block * config->block_size + offset;
    if (offset > config->block_size || size > config->block_size - offset ||
        address > source->geometry.disk_size || size > source->geometry.disk_size - address) {
        return LFS_ERR_IO;
    }
    return source->ops->read(source, buffer, size, address, size) == ESP_OK ? 0 : LFS_ERR_IO;
}

static int probe_write(const struct lfs_config *config, lfs_block_t block, lfs_off_t offset,
                       const void *buffer, lfs_size_t size)
{
    (void)config; (void)block; (void)offset; (void)buffer; (void)size;
    return LFS_ERR_IO;
}

static int probe_erase(const struct lfs_config *config, lfs_block_t block)
{
    (void)config; (void)block;
    return LFS_ERR_IO;
}

static int probe_sync(const struct lfs_config *config)
{
    (void)config;
    return 0;
}

/* Mount a read-only probe before transferring BDL ownership to VFS. Its write
 * callbacks always fail, including when the old superblock is damaged. */
static esp_err_t stored_geometry(esp_blockdev_handle_t source, uint64_t *bytes)
{
    size_t page = source->geometry.read_size;
    if (page < 128 || page > UINT32_MAX || (page & (page - 1)) ||
        source->geometry.write_size != page || source->geometry.erase_size != page ||
        !source->geometry.disk_size || source->geometry.disk_size % page) {
        return ESP_ERR_INVALID_SIZE;
    }
    const struct lfs_config config = {
        .context = source, .read = probe_read, .prog = probe_write,
        .erase = probe_erase, .sync = probe_sync,
        .read_size = page, .prog_size = page, .block_size = page, .block_count = 0,
        .cache_size = page, .lookahead_size = 16, .block_cycles = -1,
    };
    lfs_t fs;
    int result = lfs_mount(&fs, &config);
    if (result) return result == LFS_ERR_NOMEM ? ESP_ERR_NO_MEM : ESP_FAIL;
    struct lfs_fsinfo info;
    result = lfs_fs_stat(&fs, &info);
    int unmount = lfs_unmount(&fs);
    if (result || unmount) return ESP_FAIL;
    uint64_t stored = (uint64_t)info.block_count * info.block_size;
    if (!info.block_count || info.block_size != page || stored > source->geometry.disk_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    *bytes = stored;
    return ESP_OK;
}

esp_err_t usbd_nand_open(usbd_nand_t *nand)
{
    if (!nand) return ESP_ERR_INVALID_ARG;
    if (nand->mounted) return ESP_OK;
    if (nand->spi || nand->bus_initialized || nand->blockdev) return ESP_ERR_INVALID_STATE;
    ESP_RETURN_ON_ERROR(release_pin(BSP_NAND_HOLD), TAG, "NAND HOLD");
    ESP_RETURN_ON_ERROR(release_pin(BSP_NAND_WP), TAG, "NAND WP");

    const spi_device_interface_config_t device = {
        .clock_speed_hz = BSP_NAND_FLASH_DEFAULT_CLOCK_HZ,
        .mode = 0,
        .spics_io_num = BSP_NAND_CS,
        .queue_size = BSP_NAND_FLASH_DEFAULT_QUEUE_SIZE,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    const spi_bus_config_t bootstrap = {
        .mosi_io_num = BSP_NAND_D, .miso_io_num = BSP_NAND_Q, .sclk_io_num = BSP_NAND_CLK,
        .quadhd_io_num = GPIO_NUM_NC, .quadwp_io_num = GPIO_NUM_NC, .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(BSP_NAND_SPI_HOST, &bootstrap, SPI_DMA_CH_AUTO);
    nand->bus_initialized = err == ESP_OK;
    if (err == ESP_OK) err = spi_bus_add_device(BSP_NAND_SPI_HOST, &device, &nand->spi);
    if (err == ESP_OK) atomic_store(&observed_spi, nand->spi);
    if (err == ESP_OK) err = enable_quad_mode(nand->spi);
    esp_err_t cleanup = usbd_nand_close(nand);
    if (err != ESP_OK) return err;
    if (cleanup != ESP_OK) return cleanup;

    const spi_bus_config_t bus = {
        .mosi_io_num = BSP_NAND_D, .miso_io_num = BSP_NAND_Q, .sclk_io_num = BSP_NAND_CLK,
        .quadhd_io_num = BSP_NAND_HOLD, .quadwp_io_num = BSP_NAND_WP, .max_transfer_sz = 4096,
    };
    err = spi_bus_initialize(BSP_NAND_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
    nand->bus_initialized = err == ESP_OK;
    if (err == ESP_OK) err = spi_bus_add_device(BSP_NAND_SPI_HOST, &device, &nand->spi);
    if (err == ESP_OK) atomic_store(&observed_spi, nand->spi);
    if (err == ESP_OK) {
        usbd_storage_metadata_begin(nand->spi);
        spi_nand_flash_config_t config = {
            .device_handle = nand->spi, .gc_factor = 0,
            .io_mode = SPI_NAND_IO_MODE_QIO, .flags = SPI_DEVICE_HALFDUPLEX,
        };
        err = spi_nand_flash_init_with_layers(&config, &nand->blockdev);
    }
    uint64_t bytes = 0;
    if (err == ESP_OK) err = stored_geometry(nand->blockdev, &bytes);
    if (err == ESP_OK) {
        nand->blockdev->geometry.disk_size = bytes;
        esp_blockdev_handle_t facade = NULL;
        err = usbd_storage_blockdev_wrap(nand->blockdev, 64U * 1024U, &facade);
        if (err == ESP_OK) {
            nand->blockdev = facade;
            usbd_storage_blockdev_set_release_flag(facade, &nand->blockdev_released);
            esp_err_t small = usbd_storage_blockdev_enable_small_reads(facade, usbd_nand_read_slice, 16);
            if (small == ESP_ERR_NOT_SUPPORTED) {
                ESP_LOGW(TAG, "NAND page cache unavailable; retaining full-page reads");
            } else {
                err = small;
            }
        }
    }
    if (err == ESP_OK) {
        const esp_vfs_littlefs_conf_t config = {
            .base_path = "/nand", .blockdev = nand->blockdev,
            .format_if_mount_failed = false, .read_only = false,
            .dont_mount = false, .grow_on_mount = false,
        };
        err = esp_vfs_littlefs_register(&config);
        if (err != ESP_OK) {
            /* Early esp_vfs_littlefs_register failures return before taking
             * BDL ownership; only clear nand->blockdev if release actually ran. */
            if (nand->blockdev_released) {
                nand->blockdev = NULL;
            }
        } else {
            nand->mounted = true;
        }
    }
    if (err != ESP_OK) {
        esp_err_t close_err = usbd_nand_close(nand);
        if (close_err != ESP_OK) ESP_LOGE(TAG, "NAND cleanup: %s", esp_err_to_name(close_err));
    }
    return err;
}
