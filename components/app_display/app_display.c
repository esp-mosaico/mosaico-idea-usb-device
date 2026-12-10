// SPDX-License-Identifier: Apache-2.0

#include "app_display.h"

#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_lcd_io_spi.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "gsp_board";

esp_err_t __real_spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config,
                                    spi_dma_chan_t dma_chan);
esp_err_t __real_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus,
                                        const esp_lcd_panel_io_spi_config_t *config,
                                        esp_lcd_panel_io_handle_t *out_io);

/* The BSP has no transfer-size/queue policy fields. Keep its stable internal
 * DMA path, with one bounded bounce buffer while the camera owns DMA SRAM. */
esp_err_t __wrap_spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config,
                                    spi_dma_chan_t dma_chan)
{
    if (host != BSP_LCD_SPI_HOST || !config ||
        (config->sclk_io_num != BSP_LCD_SCL_V1_0 && config->sclk_io_num != BSP_LCD_SCL_V1_2) ||
        config->data0_io_num != BSP_LCD_DATA0 || config->data1_io_num != BSP_LCD_DATA1 ||
        config->data2_io_num != BSP_LCD_DATA2 || config->data3_io_num != BSP_LCD_DATA3) {
        return __real_spi_bus_initialize(host, config, dma_chan);
    }
    spi_bus_config_t bounded = *config;
    /* Four RGB565 rows fit one DMA descriptor. The pinned driver rounds this
     * to at most 4095 bytes, rather than the BSP's two-descriptor 8190 bytes. */
    bounded.max_transfer_sz = BSP_LCD_H_RES * 4 * BSP_LCD_BITS_PER_PIXEL / 8;
    return __real_spi_bus_initialize(host, &bounded, dma_chan);
}

esp_err_t __wrap_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus,
                                        const esp_lcd_panel_io_spi_config_t *config,
                                        esp_lcd_panel_io_handle_t *out_io)
{
    if (bus != BSP_LCD_SPI_HOST || !config ||
        config->cs_gpio_num != BSP_LCD_CS || !config->flags.quad_mode) {
        return __real_esp_lcd_new_panel_io_spi(bus, config, out_io);
    }
    esp_lcd_panel_io_spi_config_t bounded = *config;
    /* Recycle the previous transaction before allocating its successor. */
    bounded.trans_queue_depth = 1;
    return __real_esp_lcd_new_panel_io_spi(bus, &bounded, out_io);
}

static esp_err_t board_display_init(esp_display_present_target_config_t *out_target)
{
    ESP_RETURN_ON_FALSE(out_target != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "present target is null");

    const bsp_display_config_t config = BSP_DISPLAY_DEFAULT_CONFIG();
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(bsp_display_new(&config, &panel), TAG,
                        "initialize CO5300");
    ESP_RETURN_ON_FALSE(panel != NULL && bsp_display_get_panel_io() != NULL,
                        ESP_ERR_INVALID_STATE, TAG, "panel/io missing");

    *out_target = (esp_display_present_target_config_t) {
        .hw = {
            .panel = panel,
            .io = bsp_display_get_panel_io(),
            .panel_type = ESP_DISPLAY_PRESENT_PANEL_IO,
            .input_pixel_format = ESP_DISPLAY_PRESENT_PIXEL_FORMAT_RGB565,
            .rotation = ESP_DISPLAY_PRESENT_ROTATE_0,
            .swap_bytes = true,
#if CONFIG_BSP_CO5300_ENABLE_TE
            .te_enabled = true,
            .te_sync = {
                .gpio_num = BSP_LCD_TE,
                .bus_freq_hz = BSP_LCD_PIXEL_CLOCK_HZ,
                .data_lines = BSP_LCD_DATA_WIDTH,
            },
#endif
        },
        .fb = {
            .mode = ESP_DISPLAY_PRESENT_MODE_AUTO,
        },
        /* One compose buffer: for full-frame PC pushes a second one measured
         * within 2% (28 vs 27.5 fps) and would cost another 460 KB of PSRAM. */
        .drawbuf = {
            .te_compose_buffers = 1,
        },
    };
    const char *te_mode = "off";
    int te_gpio = -1;
#if CONFIG_BSP_CO5300_ENABLE_TE
    te_mode = "on";
    te_gpio = BSP_LCD_TE;
#endif
    ESP_LOGI(TAG, "GSP present target %dx%d RGB565 TE=%s GPIO=%d",
             BSP_LCD_H_RES, BSP_LCD_V_RES, te_mode, te_gpio);
    return ESP_OK;
}

static _Atomic uint8_t s_fingers;
static void (*s_bsp_process)(esp_lcd_touch_handle_t, uint16_t *, uint16_t *, uint16_t *, uint8_t *, uint8_t);

/* Runs inside GSP's touch read, before GSP sees the points, so the count is
 * current when the matching pointer event reaches the app. Not called once
 * every finger has lifted. */
static void count_fingers(esp_lcd_touch_handle_t tp, uint16_t *x, uint16_t *y, uint16_t *strength,
                          uint8_t *point_num, uint8_t max_point_num)
{
    if (s_bsp_process) {
        s_bsp_process(tp, x, y, strength, point_num, max_point_num);
    }
    s_fingers = *point_num;
}

uint8_t app_display_touch_fingers(void)
{
    return s_fingers;
}

static esp_err_t board_touch_init(esp_lcd_touch_handle_t *out_touch)
{
    ESP_RETURN_ON_FALSE(out_touch != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "touch output is null");
    const esp_err_t err = bsp_touch_new(BSP_LCD_ROTATION_DEFAULT, out_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "touch unavailable (%s); continuing without it",
                 esp_err_to_name(err));
        *out_touch = NULL;
        return ESP_OK;
    }
    s_bsp_process = (*out_touch)->config.process_coordinates;
    (*out_touch)->config.process_coordinates = count_fingers;
    return ESP_OK;
}

esp_err_t app_display_init(esp_gsp_esp_lcd_config_t *out_config)
{
    ESP_RETURN_ON_FALSE(out_config != NULL, ESP_ERR_INVALID_ARG, TAG, "output is null");
    esp_gsp_esp_lcd_config_t config = ESP_GSP_ESP_LCD_CONFIG_INIT();
    /* CO5300 QSPI requires both the X origin and width in multiples of 4 pixels.
     * GSP defaults to no expansion; the BSP rounder only covers LVGL. */
    config.render_alignment = (esp_display_present_render_alignment_t) {
        .x_pixels = 4,
        .width_pixels = 4,
    };
    ESP_RETURN_ON_ERROR(board_display_init(&config.display), TAG, "display initialization");
    ESP_RETURN_ON_ERROR(board_touch_init(&config.touch), TAG, "touch initialization");
    *out_config = config;
    return ESP_OK;
}
