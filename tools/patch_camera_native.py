#!/usr/bin/env python3
"""Add bounded native capture only to reviewed project-private camera sources."""
import argparse
import hashlib
from pathlib import Path

BSP_SHA256 = '4b0ee0123f6c93147819e7d3d45e2c3cb4c90555389d61c2a27f143cdecd3ac4'
DVP_SHA256 = 'c3e5d973b12ab32d926d73b25fe80089b7cdd5fc2e0310ea16a358b74be9ab0c'
# This is the complete output of the unchanged canonical factory patcher.
FACTORY_CONTROLLER_SHA256 = '1c6cfcc7f939290112a2ada5da1631de8897bbd1bd3448c1b6ec3747329eaa4c'


def verified(source, expected):
    if hashlib.sha256(source).hexdigest() != expected:
        raise ValueError('Native camera source changed; review the pinned private extension')
    return source.decode()


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError('Native camera integration anchor is no longer unique')
    return text.replace(before, after, 1)


CAPACITY_CORE = '''
/* PORT owns one DVP camera lease. Configure this policy before any capture
 * buffer/controller allocation; every layer reads the same bounded capacity. */
static portMUX_TYPE usbd_camera_capacity_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t usbd_camera_capacity_width, usbd_camera_capacity_height;
static size_t usbd_camera_capacity_bytes;

esp_err_t usbd_camera_jpeg_capacity_set(uint32_t width, uint32_t height, size_t capacity)
{
    if (!width || !height || width > 4096U || height > 4096U ||
        capacity > 1024U * 1024U || capacity % 128U) {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&usbd_camera_capacity_lock);
    usbd_camera_capacity_width = width;
    usbd_camera_capacity_height = height;
    usbd_camera_capacity_bytes = capacity;
    portEXIT_CRITICAL(&usbd_camera_capacity_lock);
    return ESP_OK;
}

size_t usbd_camera_jpeg_capacity_get(uint32_t width, uint32_t height)
{
    portENTER_CRITICAL(&usbd_camera_capacity_lock);
    const size_t capacity = width == usbd_camera_capacity_width && height == usbd_camera_capacity_height
                                ? usbd_camera_capacity_bytes : 0;
    portEXIT_CRITICAL(&usbd_camera_capacity_lock);
    return capacity;
}
'''


def patch_controller(source):
    text = verified(source, FACTORY_CONTROLLER_SHA256)
    text = replace_once(text, 'static const char *TAG = "dvp_cam";',
        '''extern void *usbd_camera_backup_alloc(size_t alignment, size_t size, uint32_t caps);
extern void usbd_camera_backup_free(void *buffer);

static const char *TAG = "dvp_cam";''')
    text = replace_once(text,
        'heap_caps_aligned_alloc(alignment_size, fb_size_in_bytes, DVP_CAM_BK_BUFFER_ALLOC_CAPS)',
        'usbd_camera_backup_alloc(alignment_size, fb_size_in_bytes, DVP_CAM_BK_BUFFER_ALLOC_CAPS)')
    backup_free = 'heap_caps_free(ctlr->backup_buffer);'
    if text.count(backup_free) != 2:
        raise ValueError('DVP backup teardown anchors changed')
    text = text.replace(backup_free, 'usbd_camera_backup_free(ctlr->backup_buffer);')
    text = replace_once(text,
        '    ESP_RETURN_ON_ERROR(esp_cache_msync((void *)(trans.buffer), trans.buflen, ESP_CACHE_MSYNC_FLAG_DIR_M2C),',
        '''    ESP_RETURN_ON_FALSE_ISR(trans.buffer && trans.buflen >= ctlr->fb_size_in_bytes,
                                ESP_ERR_INVALID_SIZE, TAG, "capture buffer is smaller than DMA capacity");
    ESP_RETURN_ON_ERROR(esp_cache_msync((void *)(trans.buffer), ctlr->fb_size_in_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C),''')
    text = replace_once(text,
        '    /* Check JPEG header TAG: ff:d8 */',
        '    if (!buffer || size < 4U) { return 0; }\n\n    /* Check JPEG header TAG: ff:d8 */')
    text = replace_once(text,
        '    uint32_t recv_buffer_size;\n\n    if (ctlr->pic_format_jpeg) {',
        '''    uint32_t recv_buffer_size;
    /* Saturated compressed DMA is indistinguishable from a truncated frame.
     * Reject before cache invalidation or SOI/EOI scanning; never read beyond
     * the actual capacity, even when a hardware counter reports excess. */
    if (ctlr->pic_format_jpeg && (dma_recv_size < 4U || dma_recv_size >= ctlr->fb_size_in_bytes)) {
        return 0;
    }

    if (ctlr->pic_format_jpeg) {''')
    text = replace_once(text,
        'static esp_err_t esp_cam_ctlr_dvp_cam_get_frame_size(',
        CAPACITY_CORE + '\nstatic esp_err_t esp_cam_ctlr_dvp_cam_get_frame_size(')
    text = replace_once(text,
        '        *p_size = config->h_res * config->v_res;',
        '''        *p_size = usbd_camera_jpeg_capacity_get(config->h_res, config->v_res);
        if (!*p_size) { return ESP_ERR_INVALID_STATE; }''')
    return text


DVP_INIT = '''
extern size_t usbd_camera_jpeg_capacity_get(uint32_t width, uint32_t height);

static esp_err_t usbd_camera_native_init_config(esp_video_device_common_t *common,
                                               const esp_cam_sensor_format_t *sensor_fmt,
                                               esp_video_device_common_init_data_t *config)
{
    (void)common;
    if (sensor_fmt->format == ESP_CAM_SENSOR_PIXFORMAT_JPEG) {
        config->sizeimage = usbd_camera_jpeg_capacity_get(sensor_fmt->width, sensor_fmt->height);
        if (!config->sizeimage) { return ESP_ERR_INVALID_STATE; }
    }
    return ESP_OK;
}

static void usbd_camera_native_commit_init_config(esp_video_device_common_t *common,
                                                  const esp_cam_sensor_format_t *sensor_fmt,
                                                  const esp_video_device_common_init_data_t *config)
{
#if ESP_VIDEO_DVP_DEVICE_CONV_FORMAT
    dvp_commit_init_config(common, sensor_fmt, config);
#else
    (void)sensor_fmt;
    (void)config;
#endif
    /* The pinned video core records size in buf_info, but leaves G_FMT's
     * sizeimage stale. Publish the actual committed/aligned buffer capacity;
     * never infer it from JPEG pixel dimensions or the requested hint. */
    STREAM_FORMAT(CAPTURE_VIDEO_STREAM(common->video))->fmt.pix.sizeimage =
        CAPTURE_VIDEO_BUF_SIZE(common->video);
}
'''


def patch_dvp(source):
    text = verified(source, DVP_SHA256)
    text = replace_once(text, 'static const esp_video_device_intf_t s_dvp_device_intf = {',
                        DVP_INIT + '\nstatic const esp_video_device_intf_t s_dvp_device_intf = {\n'
                        '    .start_init_config = usbd_camera_native_init_config,')
    text = replace_once(text,
                        '#if ESP_VIDEO_DVP_DEVICE_CONV_FORMAT\n'
                        '    .commit_init_config = dvp_commit_init_config,\n#endif',
                        '    .commit_init_config = usbd_camera_native_commit_init_config,')
    return text


def patch_bsp(source, extension):
    text = verified(source, BSP_SHA256)
    text = replace_once(text,
        '    ESP_RETURN_ON_ERROR(camera_flash_force_off(), TAG, "initialize camera flash GPIO failed");\n',
        '')
    text = replace_once(text,
        '    /* Camera D2 reuses the built-in USB Serial/JTAG pad. */',
        '''    /* Claim before configuring the flash: a duplicate acquire must not
     * reconfigure an output owned by the current camera. */
    const esp_err_t flash_ret = camera_flash_force_off();
    if (flash_ret != ESP_OK) {
        /* GPIO34 is valid; reset also rolls back a partial GPIO reservation. */
        (void)gpio_reset_pin(GPIO_NUM_34);
        portENTER_CRITICAL(&s_hardware_lock);
        s_hardware_claimed = false;
        portEXIT_CRITICAL(&s_hardware_lock);
        return flash_ret;
    }

    /* Camera D2 reuses the built-in USB Serial/JTAG pad. */''')
    text = replace_once(text,
        '    if (restore_clock) {\n        usb_serial_jtag_ll_enable_bus_clock(true);\n    }',
        '''    /* The flash output belongs to this camera lease. Leave its P-MOS
     * gate high, then release the GPIO reservation before the next acquire. */
    ESP_RETURN_ON_ERROR(gpio_set_level(GPIO_NUM_34, 1), TAG, "release camera flash off failed");
    ESP_RETURN_ON_ERROR(gpio_reset_pin(GPIO_NUM_34), TAG, "release camera flash GPIO failed");

    if (restore_clock) {
        usb_serial_jtag_ll_enable_bus_clock(true);
    }''')
    text = replace_once(text, '#include "mosaico_module_camera.h"',
        '#include "mosaico_module_camera.h"\n#include "usbd_camera_sensor.h"\n'
        'extern size_t usbd_camera_jpeg_capacity_get(uint32_t width, uint32_t height);\n'
        'extern esp_err_t usbd_camera_jpeg_capacity_set(uint32_t width, uint32_t height, size_t capacity);')
    text = replace_once(text, '    format.fmt.pix.pixelformat = camera->config.pixel_format;',
        '''    format.fmt.pix.pixelformat = camera->config.pixel_format;
    if (camera->config.pixel_format == V4L2_PIX_FMT_JPEG) {
        format.fmt.pix.sizeimage = usbd_camera_jpeg_capacity_get(requested_width, requested_height);
        ESP_RETURN_ON_FALSE(format.fmt.pix.sizeimage, ESP_ERR_INVALID_STATE, TAG, "JPEG capacity not configured");
    }''')
    text = replace_once(text,
        '(active.pixel_format == V4L2_PIX_FMT_UYVY || active.pixel_format == V4L2_PIX_FMT_RGB565 ||',
        '(active.pixel_format == V4L2_PIX_FMT_UYVY || active.pixel_format == V4L2_PIX_FMT_YUYV ||\n'
        '             active.pixel_format == V4L2_PIX_FMT_RGB565 ||')
    return text + '\n' + extension


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kind', choices=('bsp', 'dvp', 'controller'), required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--extension', type=Path)
    args = parser.parse_args()
    try:
        source = args.source.read_bytes()
        if args.kind == 'bsp':
            if not args.extension:
                parser.error('--extension is required for the private BSP adapter')
            result = patch_bsp(source, args.extension.read_text())
        else:
            result = (patch_dvp if args.kind == 'dvp' else patch_controller)(source)
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)


if __name__ == '__main__':
    main()
