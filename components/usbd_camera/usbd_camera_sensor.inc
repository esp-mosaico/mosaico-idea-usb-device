// SPDX-License-Identifier: Apache-2.0
// Appended only to the SHA-pinned, project-private BSP camera translation unit.
#include <stdio.h>
#include "esp_video_ioctl.h"
#include "usbd_camera_capture_clock.h"

#define USBD_SENSOR_ENUM_LIMIT 64U

esp_err_t usbd_camera_sensor_timing(mosaico_camera_handle_t camera, uint32_t values[10])
{
    if (!camera || !values)
        return ESP_ERR_INVALID_ARG;
    const uint16_t registers[10] = {0x320c, 0x320d, 0x320e, 0x320f, 0x36e9,
                                    0x36ea, 0x36eb, 0x36ec, 0x36ed, 0x01f4};
    memset(values, 0, 10U * sizeof(*values));
    xSemaphoreTake(camera->lock, portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (!camera->opened || !camera->streaming || camera->fd < 0)
        goto done;
    if (camera->sensor_id.pid != 0xda4a) {
        result = ESP_ERR_NOT_SUPPORTED;
        goto done;
    }
    for (unsigned i = 0; i < 10U; ++i) {
        esp_cam_sensor_reg_val_t value = {.regaddr = registers[i]};
        result = sensor_register_access(camera->fd, ESP_CAM_SENSOR_IOC_G_REG, &value);
        if (result != ESP_OK)
            break;
        values[i] = value.value;
    }
done:
    xSemaphoreGive(camera->lock);
    return result;
}

static uint32_t usbd_sensor_fourcc(esp_cam_sensor_output_format_t format)
{
    switch (format) {
    case ESP_CAM_SENSOR_PIXFORMAT_JPEG: return V4L2_PIX_FMT_JPEG;
    case ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY: return V4L2_PIX_FMT_UYVY;
    case ESP_CAM_SENSOR_PIXFORMAT_YUV422_YUYV: return V4L2_PIX_FMT_YUYV;
    default: return 0;
    }
}

static bool usbd_sensor_capture_profile(uint16_t pid, const esp_cam_sensor_format_t *format, uint32_t fourcc)
{
    if (pid != 0xda4a || fourcc != V4L2_PIX_FMT_UYVY)
        return true;
    /* VGA uses the faster vendor timing with the factory crop window. HD
     * retains the verified low-clock profile for the board's DVP budget. */
    if (format->width == 640 && format->height == 480)
        return format->fps == usbd_camera_capture_sensor_rate();
    return format->width != 1280 || format->height != 720 || format->fps == 15;
}

static bool usbd_sensor_idle(mosaico_camera_handle_t camera)
{
    if (!camera->video_initialized || camera->opened || camera->streaming || camera->fd >= 0 ||
        count_outstanding_buffers(camera)) {
        return false;
    }
    for (unsigned i = 0; i < CAMERA_MAX_BUFFER_COUNT; ++i) {
        if (camera->buffers[i]) return false;
    }
    return true;
}

static esp_err_t usbd_sensor_temp_close(mosaico_camera_handle_t camera, esp_err_t result)
{
    if (camera->fd >= 0) {
        if (close(camera->fd) != 0) {
            /* Keep the fd attached to the BSP handle for checked teardown. */
            return ESP_FAIL;
        }
        camera->fd = -1;
    }
    return result;
}

esp_err_t usbd_camera_sensor_probe(mosaico_camera_handle_t camera, usbd_camera_sensor_caps_t *caps)
{
    if (!camera || !caps) return ESP_ERR_INVALID_ARG;
    memset(caps, 0, sizeof(*caps));
    xSemaphoreTake(camera->lock, portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (!usbd_sensor_idle(camera)) goto done;
    camera->fd = open(ESP_VIDEO_DVP_DEVICE_NAME, O_RDWR);
    if (camera->fd < 0) {
        result = ESP_ERR_NOT_FOUND;
        goto done;
    }
    esp_cam_sensor_id_t id = {0};
    result = camera_get_sensor_id(camera->fd, &id);
    if (result != ESP_OK) goto close_fd;
    caps->pid = id.pid;
    snprintf(caps->name, sizeof(caps->name), "%s", camera_sensor_name(id.pid));
    for (unsigned i = 0; i < USBD_SENSOR_ENUM_LIMIT; ++i) {
        struct v4l2_sensor_format_enum item = {.index = i};
        if (ioctl(camera->fd, VIDIOC_ENUM_SENSOR_FMT, &item) != 0) {
            result = errno == EINVAL && caps->count ? ESP_OK : ESP_FAIL;
            goto close_fd;
        }
        const uint32_t fourcc = usbd_sensor_fourcc(item.format.format);
        if (!fourcc || item.format.port != ESP_CAM_SENSOR_DVP ||
            !usbd_sensor_capture_profile(caps->pid, &item.format, fourcc)) continue;
        unsigned slot = 0;
        while (slot < caps->count &&
               (caps->formats[slot].width != item.format.width ||
                caps->formats[slot].height != item.format.height ||
                caps->formats[slot].pixel_format != fourcc)) ++slot;
        if (slot == USBD_CAMERA_SENSOR_FORMATS) {
            caps->truncated = true;
            continue;
        }
        if (slot == caps->count) {
            ++caps->count;
            caps->formats[slot] = (usbd_camera_sensor_format_t){item.format.width, item.format.height,
                                                               fourcc, item.format.fps};
        } else if (caps->formats[slot].frame_rate < item.format.fps) {
            caps->formats[slot].frame_rate = item.format.fps;
        }
    }
    caps->truncated = true;
    result = caps->count ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
close_fd:
    result = usbd_sensor_temp_close(camera, result);
done:
    xSemaphoreGive(camera->lock);
    return result;
}

esp_err_t usbd_camera_sensor_configure(mosaico_camera_handle_t camera, uint32_t width, uint32_t height,
                                     uint32_t pixel_format, size_t jpeg_capacity)
{
    if (!camera || !width || !height ||
        (pixel_format != V4L2_PIX_FMT_JPEG && pixel_format != V4L2_PIX_FMT_UYVY &&
         pixel_format != V4L2_PIX_FMT_YUYV) ||
        (pixel_format == V4L2_PIX_FMT_JPEG &&
         (!jpeg_capacity || jpeg_capacity > USBD_CAMERA_JPEG_CAPACITY || jpeg_capacity % 128U)) ||
        (pixel_format != V4L2_PIX_FMT_JPEG && jpeg_capacity)) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(camera->lock, portMAX_DELAY);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (!usbd_sensor_idle(camera)) goto done;
    camera->fd = open(ESP_VIDEO_DVP_DEVICE_NAME, O_RDWR);
    if (camera->fd < 0) {
        result = ESP_ERR_NOT_FOUND;
        goto done;
    }
    esp_cam_sensor_id_t id = {0};
    result = camera_get_sensor_id(camera->fd, &id);
    if (result != ESP_OK) goto close_fd;
    esp_cam_sensor_format_t selected = {0};
    for (unsigned i = 0; i < USBD_SENSOR_ENUM_LIMIT; ++i) {
        struct v4l2_sensor_format_enum item = {.index = i};
        if (ioctl(camera->fd, VIDIOC_ENUM_SENSOR_FMT, &item) != 0) {
            if (errno != EINVAL) {
                result = ESP_FAIL;
                goto close_fd;
            }
            break;
        }
        if (item.format.port == ESP_CAM_SENSOR_DVP && item.format.width == width &&
            item.format.height == height && usbd_sensor_fourcc(item.format.format) == pixel_format &&
            usbd_sensor_capture_profile(id.pid, &item.format, pixel_format) &&
            (!selected.regs || item.format.fps > selected.fps)) {
            selected = item.format;
        }
    }
    if (!selected.regs) {
        result = ESP_ERR_NOT_SUPPORTED;
        goto close_fd;
    }
    esp_cam_sensor_format_t previous = {0};
    result = camera_ioctl(camera->fd, VIDIOC_G_SENSOR_FMT, &previous, "get native sensor format");
    if (result != ESP_OK) goto close_fd;
    const size_t previous_capacity = usbd_camera_jpeg_capacity_get(previous.width, previous.height);
    result = usbd_camera_jpeg_capacity_set(width, height, jpeg_capacity);
    if (result != ESP_OK) goto close_fd;
    result = camera_ioctl(camera->fd, VIDIOC_S_SENSOR_FMT, &selected, "select native sensor format");
    if (result == ESP_OK) {
        struct v4l2_format actual = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE};
        result = camera_ioctl(camera->fd, VIDIOC_G_FMT, &actual, "verify native capture format");
        if (result == ESP_OK &&
            (actual.fmt.pix.width != width || actual.fmt.pix.height != height ||
             actual.fmt.pix.pixelformat != pixel_format ||
             (pixel_format == V4L2_PIX_FMT_JPEG && actual.fmt.pix.sizeimage != jpeg_capacity))) {
            ESP_LOGE(TAG, "Native format mismatch: requested %lux%lu/0x%08lx capacity=%lu; actual %lux%lu/0x%08lx sizeimage=%lu",
                     (unsigned long)width, (unsigned long)height, (unsigned long)pixel_format,
                     (unsigned long)jpeg_capacity, (unsigned long)actual.fmt.pix.width,
                     (unsigned long)actual.fmt.pix.height, (unsigned long)actual.fmt.pix.pixelformat,
                     (unsigned long)actual.fmt.pix.sizeimage);
            result = ESP_ERR_INVALID_SIZE;
        }
    }
    if (result != ESP_OK) {
        /* No MMAP/controller exists. Restore the old policy and native format
         * if possible; the caller still tears down on any reported failure. */
        (void)usbd_camera_jpeg_capacity_set(previous.width, previous.height, previous_capacity);
        (void)camera_ioctl(camera->fd, VIDIOC_S_SENSOR_FMT, &previous, "restore native sensor format");
        goto close_fd;
    }
    camera->config.width = width;
    camera->config.height = height;
    camera->config.pixel_format = pixel_format;
close_fd:
    result = usbd_sensor_temp_close(camera, result);
done:
    xSemaphoreGive(camera->lock);
    return result;
}
