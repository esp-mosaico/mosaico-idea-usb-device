// SPDX-License-Identifier: Apache-2.0
/* Included only by the generated, exact-pinned dhara_glue.c translation unit.
 * Keep the private map type in its owning driver rather than duplicating it. */
#include "usbd_storage_nand_slice.h"

esp_err_t usbd_nand_read_slice(esp_blockdev_handle_t source, uint8_t *out,
                              uint64_t address, size_t length, bool *full_page_required)
{
    if (!full_page_required) return ESP_ERR_INVALID_ARG;
    *full_page_required = false;
    if (!source || !source->ctx || (!out && length)) return ESP_ERR_INVALID_ARG;
    size_t page_size = source->geometry.read_size;
    if (!page_size || address > source->geometry.disk_size ||
        length > source->geometry.disk_size - address || length > page_size - address % page_size ||
        address / page_size > UINT32_MAX) return ESP_ERR_INVALID_SIZE;
    if (!length) return ESP_OK;
    esp_blockdev_handle_t raw = source->ctx;
    spi_nand_flash_device_t *dev = raw->ctx;
    if (!dev || !dev->ops_priv_data || !dev->mutex || !raw->ops || !raw->ops->read ||
        dev->chip.page_size != page_size) return ESP_ERR_INVALID_ARG;
    spi_nand_flash_dhara_priv_data_t *state = dev->ops_priv_data;
    dhara_error_t map_error = DHARA_E_NONE;
    dhara_page_t physical;
    esp_err_t result = ESP_OK;
    xSemaphoreTake(dev->mutex, portMAX_DELAY);
    if (dhara_map_find(&state->dhara_map, (dhara_sector_t)(address / page_size),
                       &physical, &map_error) < 0) {
        if (map_error == DHARA_E_NOT_FOUND) {
            memset(out, 0xff, length);
            dev->chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_OK;
        } else {
            result = ESP_ERR_FLASH_BASE + map_error;
        }
    } else {
        result = raw->ops->read(raw, out, length,
                                (uint64_t)physical * page_size + address % page_size, length);
        if (result == ESP_OK && dev->chip.ecc_data.ecc_corrected_bits_status != NAND_ECC_OK) {
            /* The caller must use the original full-page API after this mutex
             * is released. It owns ECC refresh and needs all page bytes. */
            *full_page_required = true;
        }
    }
    xSemaphoreGive(dev->mutex);
    return result;
}
