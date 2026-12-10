// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage.h"
#include "usbd_storage_image.h"
#include "usbd_storage_nand.h"
#include "usbd_storage_allocator.h"

#include "diskio_bdl.h"
#include "diskio_impl.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "ff.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <stdio.h>
#include <string.h>

/* This singleton is owned exclusively by the USB task. No other component
 * mounts /nand or the FAT image during its lifetime. */
static struct {
    usbd_nand_t nand;
    usbd_image_t image;
    bool open;
} s;

static const char *TAG = "usbd_storage";

static struct {
    char image_dir[USBD_IMAGE_PATH_BYTES];
    uint64_t size_bytes;
} s_cfg;

static const char *active_image_dir(void)
{
    return s_cfg.image_dir[0] ? s_cfg.image_dir : "/nand/usb-port/udisk";
}

static uint64_t active_size_bytes(void)
{
    return s_cfg.size_bytes ? s_cfg.size_bytes : (uint64_t)CONFIG_USBD_STORAGE_MIB * 1024U * 1024U;
}

esp_err_t usbd_storage_configure(const usbd_storage_config_t *cfg)
{
    if (s.open) return ESP_ERR_INVALID_STATE;
    if (!cfg) {
        memset(&s_cfg, 0, sizeof(s_cfg));
        return ESP_OK;
    }
    if (cfg->image_dir) {
        size_t len = strlen(cfg->image_dir);
        if (len < 7 || len >= sizeof(s_cfg.image_dir) || strncmp(cfg->image_dir, "/nand/", 6) != 0) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    if (cfg->size_bytes != 0 &&
        (cfg->size_bytes < (4ULL * 1024U * 1024U) || cfg->size_bytes > USBD_IMAGE_MAX_BYTES ||
         cfg->size_bytes % USBD_IMAGE_CHUNK_BYTES != 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cfg->image_dir) {
        snprintf(s_cfg.image_dir, sizeof(s_cfg.image_dir), "%s", cfg->image_dir);
    } else {
        s_cfg.image_dir[0] = 0;
    }
    s_cfg.size_bytes = cfg->size_bytes;
    return ESP_OK;
}

typedef struct {
    uint64_t nand_us, allocator_us, space_us, image_us, fat_us, ready_us;
    uint64_t read_us, write_us, sync_us;
    uint32_t reads, writes, syncs, read_bytes, write_bytes, sync_max_us;
    int error;
    bool ready;
} storage_profile_t;
static storage_profile_t io_profile;
static portMUX_TYPE io_profile_mux = portMUX_INITIALIZER_UNLOCKED;

int usbd_storage_diagnostics(char *out, size_t capacity)
{
    if (!out || !capacity) return -1;
    storage_profile_t p;
    taskENTER_CRITICAL(&io_profile_mux);
    p = io_profile;
    taskEXIT_CRITICAL(&io_profile_mux);
    usbd_nand_profile_t n;
    usbd_nand_profile_get(&n);
    usbd_storage_allocator_stats_t allocator;
    usbd_storage_allocator_get(&allocator);
    int count = snprintf(out, capacity,
        "{\"ready\":%s,\"error\":%d,\"open_us\":{\"nand\":%llu,\"allocator\":%llu,\"space\":%llu,\"image\":%llu,\"fat\":%llu,\"total\":%llu},"
        "\"allocator\":{\"restored\":%s,\"restore_error\":%d,\"saved\":%s,\"save_error\":%d},"
        "\"io\":{\"reads\":%lu,\"read_bytes\":%lu,\"read_us\":%llu,\"writes\":%lu,\"write_bytes\":%lu,\"write_us\":%llu,\"syncs\":%lu,\"sync_us\":%llu,\"sync_max_us\":%lu},"
        "\"nand\":{\"spi_calls\":%lu,\"spi_us\":%llu,\"page_reads\":%lu,\"programs\":%lu,\"erases\":%lu,\"status_reads\":%lu,\"errors\":%lu,\"metadata_hits\":%lu,\"metadata_misses\":%lu,\"metadata_skipped_ecc\":%lu}}",
        p.ready ? "true" : "false", p.error,
        (unsigned long long)p.nand_us, (unsigned long long)p.allocator_us, (unsigned long long)p.space_us,
        (unsigned long long)p.image_us, (unsigned long long)p.fat_us, (unsigned long long)p.ready_us,
        allocator.restored ? "true" : "false", allocator.restore_result,
        allocator.saved ? "true" : "false", allocator.save_result,
        (unsigned long)p.reads, (unsigned long)p.read_bytes, (unsigned long long)p.read_us,
        (unsigned long)p.writes, (unsigned long)p.write_bytes, (unsigned long long)p.write_us,
        (unsigned long)p.syncs, (unsigned long long)p.sync_us, (unsigned long)p.sync_max_us,
        (unsigned long)n.calls, (unsigned long long)n.spi_us, (unsigned long)n.page_reads,
        (unsigned long)n.programs, (unsigned long)n.erases, (unsigned long)n.status_reads, (unsigned long)n.errors,
        (unsigned long)n.metadata_hits, (unsigned long)n.metadata_misses, (unsigned long)n.metadata_skipped_ecc);
    return count >= 0 && (size_t)count < capacity ? count : -1;
}

static esp_err_t image_bdl_read(esp_blockdev_handle_t dev, uint8_t *buffer, size_t buffer_size,
                               uint64_t offset, size_t length)
{
    if (buffer_size < length) return ESP_ERR_INVALID_ARG;
    return usbd_image_read(dev->ctx, offset, buffer, length);
}

static esp_err_t image_bdl_write(esp_blockdev_handle_t dev, const uint8_t *buffer,
                                uint64_t offset, size_t length)
{
    return usbd_image_write(dev->ctx, offset, buffer, length);
}

static esp_err_t image_bdl_sync(esp_blockdev_handle_t dev)
{
    return usbd_image_sync(dev->ctx);
}

static const esp_blockdev_ops_t IMAGE_BDL_OPS = {
    .read = image_bdl_read, .write = image_bdl_write, .sync = image_bdl_sync,
};

static esp_err_t format_new_image(usbd_image_t *image)
{
    esp_blockdev_t bdl = {
        .ctx = image,
        .geometry = {
            .disk_size = image->bytes,
            .read_size = USBD_IMAGE_SECTOR_BYTES,
            .write_size = USBD_IMAGE_SECTOR_BYTES,
            .erase_size = USBD_IMAGE_SECTOR_BYTES,
        },
        .ops = &IMAGE_BDL_OPS,
    };
    BYTE drive = 0xff;
    esp_err_t err = ff_diskio_get_drive(&drive);
    if (err != ESP_OK) return err;
    err = ff_diskio_register_bdl(drive, &bdl);
    if (err != ESP_OK) return err;
    char name[3] = {(char)('0' + drive), ':', 0};
    const MKFS_PARM config = {
        .fmt = FM_FAT | FM_SFD, .n_fat = 2, .align = 0, .n_root = 512, .au_size = 4096,
    };
    /* Public FatFS accepts one sector of workspace. The image cache must be
     * separate because diskio writes may replace its contents while formatting. */
    uint8_t work[USBD_IMAGE_SECTOR_BYTES];
    FRESULT result = f_mkfs(name, &config, work, sizeof(work));
    ff_diskio_unregister(drive);
    ff_diskio_clear_pdrv_bdl(&bdl);
    if (result != FR_OK) {
        ESP_LOGE(TAG, "New USB disk formatting failed (%d)", (int)result);
        return ESP_FAIL;
    }
    return usbd_image_sync(image);
}

esp_err_t usbd_storage_open(uint32_t *block_count)
{
    if (!block_count) return ESP_ERR_INVALID_ARG;
    *block_count = 0;
    if (s.open) {
        *block_count = (uint32_t)(s.image.bytes / USBD_IMAGE_SECTOR_BYTES);
        return ESP_OK;
    }
    taskENTER_CRITICAL(&io_profile_mux);
    memset(&io_profile, 0, sizeof(io_profile));
    taskEXIT_CRITICAL(&io_profile_mux);
    usbd_storage_allocator_reset();
    usbd_nand_profile_reset();
    storage_profile_t opening = {0};
    int64_t began = esp_timer_get_time(), stage = began;
    esp_err_t err = usbd_nand_open(&s.nand);
    opening.nand_us = (uint64_t)(esp_timer_get_time() - stage);
    if (err != ESP_OK) {
        opening.ready_us = opening.nand_us;
        opening.error = err;
        taskENTER_CRITICAL(&io_profile_mux);
        io_profile = opening;
        taskEXIT_CRITICAL(&io_profile_mux);
        return err;
    }
    stage = esp_timer_get_time();
    (void)usbd_storage_allocator_restore(s.nand.blockdev);
    opening.allocator_us = (uint64_t)(esp_timer_get_time() - stage);
    size_t total = 0, used = 0;
    bool created = false;
    stage = esp_timer_get_time();
    const uint64_t bytes = active_size_bytes();
    const char *dir = active_image_dir();
    err = usbd_image_open(&s.image, dir, bytes,
                          USBD_IMAGE_SPACE_UNKNOWN, &created);
    opening.image_us = (uint64_t)(esp_timer_get_time() - stage);
    if (err == ESP_ERR_NOT_FOUND) {
        /* The retained image is already allocated. A full LittleFS traversal is
         * needed only before allocating a new volume, never on every mount. */
        stage = esp_timer_get_time();
        err = esp_littlefs_blockdev_info(s.nand.blockdev, &total, &used);
        opening.space_us = (uint64_t)(esp_timer_get_time() - stage);
        if (err == ESP_OK && used > total) err = ESP_ERR_INVALID_SIZE;
        if (err == ESP_OK) {
            stage = esp_timer_get_time();
            err = usbd_image_open(&s.image, dir, bytes,
                                  total - used, &created);
            opening.image_us += (uint64_t)(esp_timer_get_time() - stage);
        }
    }
    if (err == ESP_OK && created) {
        ESP_LOGI(TAG, "Formatting newly allocated USB disk (%lu MiB)",
                 (unsigned long)(s.image.bytes / (1024U * 1024U)));
        err = format_new_image(&s.image);
    }
    stage = esp_timer_get_time();
    if (err == ESP_OK) err = usbd_image_validate_fat(&s.image);
    opening.fat_us = (uint64_t)(esp_timer_get_time() - stage);
    if (err == ESP_OK && created) err = usbd_image_commit(&s.image);
    if (err == ESP_OK) err = s.nand.blockdev->ops->sync(s.nand.blockdev);
    opening.ready_us = (uint64_t)(esp_timer_get_time() - began);
    opening.error = err;
    opening.ready = err == ESP_OK;
    taskENTER_CRITICAL(&io_profile_mux);
    io_profile = opening;
    taskEXIT_CRITICAL(&io_profile_mux);
    ESP_LOGI(TAG, "Open us: NAND %llu, allocator %llu, space %llu, image %llu, FAT %llu, total %llu",
             (unsigned long long)opening.nand_us, (unsigned long long)opening.allocator_us,
             (unsigned long long)opening.space_us,
             (unsigned long long)opening.image_us, (unsigned long long)opening.fat_us,
             (unsigned long long)opening.ready_us);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB disk unavailable: %s (NAND free %llu bytes)",
                 esp_err_to_name(err), (unsigned long long)(used <= total ? total - used : 0));
        esp_err_t close_err = usbd_storage_close();
        if (close_err != ESP_OK) ESP_LOGE(TAG, "USB disk cleanup: %s", esp_err_to_name(close_err));
        return err;
    }
    s.open = true;
    *block_count = (uint32_t)(s.image.bytes / USBD_IMAGE_SECTOR_BYTES);
    ESP_LOGI(TAG, "USB disk ready: %lu sectors of 512 bytes", (unsigned long)*block_count);
    return ESP_OK;
}

esp_err_t usbd_storage_read(uint64_t offset, void *buffer, size_t length)
{
    int64_t began = esp_timer_get_time();
    esp_err_t err = s.open ? usbd_image_read(&s.image, offset, buffer, length) : ESP_ERR_INVALID_STATE;
    uint64_t elapsed = (uint64_t)(esp_timer_get_time() - began);
    taskENTER_CRITICAL(&io_profile_mux);
    io_profile.reads++; io_profile.read_bytes += (uint32_t)length; io_profile.read_us += elapsed;
    taskEXIT_CRITICAL(&io_profile_mux);
    return err;
}

esp_err_t usbd_storage_write(uint64_t offset, const void *buffer, size_t length)
{
    int64_t began = esp_timer_get_time();
    esp_err_t err = s.open ? usbd_image_write(&s.image, offset, buffer, length) : ESP_ERR_INVALID_STATE;
    uint64_t elapsed = (uint64_t)(esp_timer_get_time() - began);
    taskENTER_CRITICAL(&io_profile_mux);
    io_profile.writes++; io_profile.write_bytes += (uint32_t)length; io_profile.write_us += elapsed;
    taskEXIT_CRITICAL(&io_profile_mux);
    return err;
}

esp_err_t usbd_storage_sync(void)
{
    if (!s.open) return ESP_ERR_INVALID_STATE;
    int64_t began = esp_timer_get_time();
    esp_err_t err = usbd_image_sync(&s.image);
    if (err == ESP_OK) err = s.nand.blockdev->ops->sync(s.nand.blockdev);
    uint32_t elapsed = (uint32_t)(esp_timer_get_time() - began);
    taskENTER_CRITICAL(&io_profile_mux);
    io_profile.syncs++; io_profile.sync_us += elapsed;
    if (elapsed > io_profile.sync_max_us) io_profile.sync_max_us = elapsed;
    taskEXIT_CRITICAL(&io_profile_mux);
    return err;
}

esp_err_t usbd_storage_close(void)
{
    bool modified = s.image.modified;
    esp_err_t err = usbd_image_close(&s.image);
    s.open = false;
    taskENTER_CRITICAL(&io_profile_mux);
    io_profile.ready = false;
    taskEXIT_CRITICAL(&io_profile_mux);
    if (err == ESP_OK && s.nand.mounted && s.nand.blockdev && s.nand.blockdev->ops && s.nand.blockdev->ops->sync) {
        err = s.nand.blockdev->ops->sync(s.nand.blockdev);
    }
    size_t checkpoint_bytes = 0;
    void *checkpoint = err == ESP_OK && modified && s.nand.mounted ?
        usbd_storage_allocator_prepare(s.nand.blockdev, &checkpoint_bytes) : NULL;
    esp_err_t close_err = usbd_nand_close(&s.nand);
    usbd_storage_allocator_commit(checkpoint, checkpoint_bytes, err == ESP_OK && close_err == ESP_OK);
    return err == ESP_OK ? close_err : err;
}
