// SPDX-License-Identifier: Apache-2.0
// One removable, writable MSC LUN. Only the USB task owns backend handles;
// the short snapshot lock never covers storage I/O or TinyUSB calls.
#include <limits.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "usbx_priv.h"

static const char *TAG = "usbx_storage";
static struct {
    portMUX_TYPE mux;
    usbx_storage_backend_t backend;
    bool active, opened, ready, ejected, error, prevent;
    uint32_t blocks, read_bytes, written_bytes;
} disk = {.mux = portMUX_INITIALIZER_UNLOCKED};

esp_err_t usbx_storage_configure(const usbx_storage_backend_t *backend)
{
    if (!backend || !backend->open || !backend->read || !backend->write ||
        !backend->sync || !backend->close)
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&disk.mux);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!disk.active && !disk.opened) {
        disk.backend = *backend;
        err = ESP_OK;
    }
    taskEXIT_CRITICAL(&disk.mux);
    return err;
}

void usbx_storage_start(void)
{
    taskENTER_CRITICAL(&disk.mux);
    disk.active = true;
    disk.ready = disk.ejected = disk.error = disk.prevent = false;
    disk.blocks = disk.read_bytes = disk.written_bytes = 0;
    usbx_storage_backend_t backend = disk.backend;
    taskEXIT_CRITICAL(&disk.mux);
    uint32_t blocks = 0;
    esp_err_t err = backend.open ? backend.open(backend.ctx, &blocks) : ESP_ERR_INVALID_STATE;
    bool opened = err == ESP_OK;
    if (opened && !blocks) {
        err = ESP_ERR_INVALID_SIZE;
        (void)backend.close(backend.ctx);
        opened = false;
    }
    taskENTER_CRITICAL(&disk.mux);
    disk.opened = opened;
    disk.ready = err == ESP_OK;
    disk.error = err != ESP_OK;
    disk.blocks = err == ESP_OK ? blocks : 0;
    taskEXIT_CRITICAL(&disk.mux);
    if (err != ESP_OK) ESP_LOGE(TAG, "Backing volume unavailable: %s", esp_err_to_name(err));
    else ESP_LOGI(TAG, "Writable volume: %lu sectors", (unsigned long)blocks);
}

void usbx_storage_stop(void)
{
    taskENTER_CRITICAL(&disk.mux);
    disk.active = disk.ready = false;
    bool opened = disk.opened;
    disk.prevent = false;
    taskEXIT_CRITICAL(&disk.mux);
    if (!opened) return;
    esp_err_t sync = disk.backend.sync(disk.backend.ctx);
    esp_err_t close = disk.backend.close(disk.backend.ctx);
    taskENTER_CRITICAL(&disk.mux);
    disk.opened = false;
    disk.error = disk.error || sync != ESP_OK || close != ESP_OK;
    taskEXIT_CRITICAL(&disk.mux);
    if (sync != ESP_OK || close != ESP_OK)
        ESP_LOGE(TAG, "Backing volume close: sync=%s close=%s", esp_err_to_name(sync), esp_err_to_name(close));
}

void usbx_storage_state(usbx_state_t *out)
{
    taskENTER_CRITICAL(&disk.mux);
    out->storage_ready = disk.active && disk.ready && !disk.ejected && !disk.error;
    out->storage_ejected = disk.ejected;
    out->storage_error = disk.error;
    out->storage_prevent_removal = disk.prevent;
    out->storage_blocks = disk.blocks;
    out->storage_read_bytes = disk.read_bytes;
    out->storage_written_bytes = disk.written_bytes;
    taskEXIT_CRITICAL(&disk.mux);
}

void usbx_storage_bus_reset(void)
{
    // PREVENT belongs to the old host session. Do not touch the backing
    // handles from a reset IRQ; each admitted write already syncs before ACK.
    portENTER_CRITICAL_SAFE(&disk.mux);
    disk.prevent = false;
    portEXIT_CRITICAL_SAFE(&disk.mux);
}

static bool medium(uint8_t lun)
{
    if (lun != 0 || g_usbx_desc_mode != USBX_STORAGE) return false;
    taskENTER_CRITICAL(&disk.mux);
    bool ready = disk.active && disk.ready && !disk.ejected && !disk.error;
    taskEXIT_CRITICAL(&disk.mux);
    if (!ready) tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3a, 0);
    return ready;
}

static bool io_result(esp_err_t err, bool writing)
{
    if (err == ESP_OK) return true;
    taskENTER_CRITICAL(&disk.mux);
    disk.error = true;
    taskEXIT_CRITICAL(&disk.mux);
    tud_msc_set_sense(0, SCSI_SENSE_MEDIUM_ERROR, writing ? 0x0c : 0x11, 0);
    ESP_LOGE(TAG, "%s failed: %s", writing ? "Write/sync" : "Read", esp_err_to_name(err));
    return false;
}

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4])
{
    (void)lun;
    memcpy(vendor_id, "MOSAICO ", 8);
    memcpy(product_id, "USB Storage     ", 16);
    memcpy(product_rev, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun)
{
    return medium(lun);
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size)
{
    *block_size = USBX_STORAGE_BLOCK_SIZE;
    *block_count = medium(lun) ? disk.blocks : 0;
}

bool tud_msc_is_writable_cb(uint8_t lun)
{
    return medium(lun);
}

static bool extent(uint8_t lun, uint32_t lba, uint32_t offset, const void *buffer, uint32_t length,
                   uint64_t *position)
{
    if (!medium(lun)) return false;
    uint64_t capacity = (uint64_t)disk.blocks * USBX_STORAGE_BLOCK_SIZE;
    *position = (uint64_t)lba * USBX_STORAGE_BLOCK_SIZE + offset;
    if (!buffer || length > INT32_MAX || offset >= USBX_STORAGE_BLOCK_SIZE ||
        *position > capacity || length > capacity - *position) {
        tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x21, 0);
        return false;
    }
    return true;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t length)
{
    uint64_t position;
    if (!extent(lun, lba, offset, buffer, length, &position)) return -1;
    if (!io_result(disk.backend.read(disk.backend.ctx, position, buffer, length), false)) return -1;
    taskENTER_CRITICAL(&disk.mux);
    disk.read_bytes += length;
    taskEXIT_CRITICAL(&disk.mux);
    return (int32_t)length;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t length)
{
    uint64_t position;
    if (!extent(lun, lba, offset, buffer, length, &position)) return -1;
    const int64_t began = esp_timer_get_time();
    esp_err_t err = disk.backend.write(disk.backend.ctx, position, buffer, length);
    // TinyUSB's write-complete hook runs AFTER the CSW. Sync here so a failed
    // durable write is reported before the host receives a success status.
    if (err == ESP_OK) err = disk.backend.sync(disk.backend.ctx);
    const int64_t elapsed = esp_timer_get_time() - began;
    if (elapsed >= 1000000)
        ESP_LOGW(TAG, "WRITE10 sector %lu, %lu bytes took %llu ms", (unsigned long)lba,
                 (unsigned long)length, (unsigned long long)(elapsed / 1000));
    if (!io_result(err, true)) return -1;
    taskENTER_CRITICAL(&disk.mux);
    disk.written_bytes += length;
    taskEXIT_CRITICAL(&disk.mux);
    return (int32_t)length;
}

bool tud_msc_prevent_allow_medium_removal_cb(uint8_t lun, uint8_t prohibit, uint8_t control)
{
    (void)control;
    if (!medium(lun)) return false;
    taskENTER_CRITICAL(&disk.mux);
    disk.prevent = prohibit != 0;
    taskEXIT_CRITICAL(&disk.mux);
    return true;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject)
{
    (void)power_condition;
    if (lun != 0 || g_usbx_desc_mode != USBX_STORAGE || !disk.active || !disk.opened || disk.error)
        return false;
    if (!start && load_eject && disk.prevent) {
        tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x53, 2);
        return false;
    }
    if (!io_result(disk.backend.sync(disk.backend.ctx), true)) return false;
    if (load_eject) {
        taskENTER_CRITICAL(&disk.mux);
        disk.ejected = !start;
        taskEXIT_CRITICAL(&disk.mux);
    }
    return true;
}

int32_t tud_msc_scsi_cb(uint8_t lun, const uint8_t command[16], void *buffer, uint16_t size)
{
    (void)buffer;
    (void)size;
    if (!medium(lun)) return -1;
    switch (command[0]) {
    case 0x35: // SYNCHRONIZE CACHE(10)
        return io_result(disk.backend.sync(disk.backend.ctx), true) ? 0 : -1;
    default:
        tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0);
        return -1;
    }
}
