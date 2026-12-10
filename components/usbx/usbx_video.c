// SPDX-License-Identifier: Apache-2.0
// TinyUSB receives bufferless frames. Only bounded USB payload copies exist,
// never borrowed MMAP/ROM pointers, so cancellation can safely return loans.
#include "device/usbd_pvt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "usbx_priv.h"
#include <limits.h>
#include <string.h>

static const char *TAG = "usbx_video";
#define STALE_US 1000000
#define HDR_LEN 2
#define VGA_MAX_FRAME (640u * 480u * 2u)
#ifdef ESP_PLATFORM
/* The pinned class uses uint_fast16_t for remaining frame bytes. It occupies
 * 32 bits on ESP-IDF; a 16-bit type would truncate native JPEG payloads. */
_Static_assert(UINT_FAST16_MAX >= 8u * 1024u * 1024u,
               "TinyUSB needs a 32-bit fast16 type for native JPEG frames");
#endif
typedef struct {
    const uint8_t *data;
    size_t size;
    uint32_t generation;
    bool legacy;
} frame_t;
typedef struct {
    frame_t cur, sending;
    usbx_camera_request_t request;
    bool withdraw, accepting;
    uint16_t payload;
    size_t wire_size, copied;
    int64_t interval_us, next_us, commit_us, last_done_us, last_payload_us;
    int64_t send_started_us;
    uint64_t log_send_us;
    uint32_t log_send_max_us;
    uint32_t frames, log_frames, log_bytes;
    uint8_t fps;
} cam_t;
static cam_t s_cam[USBX_CAMS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static usbx_jpeg_done_t s_done;
static void *s_done_ctx;
static usbx_camera_prepare_t s_prepare;
static void *s_prepare_ctx;
static usbx_camera_caps_t s_caps;
static int64_t s_fps_t0, s_log_t0;
static bool s_suspended;
static int64_t s_suspend_us;
static const uint8_t k_ep[USBX_CAMS] = {USBX_CAM_EP_1, USBX_CAM_EP_2};
static int swap_fn(int i)
{
    return USBX_CAMS - 1 - i;
}
static uint32_t next_generation(uint32_t n)
{
    return ++n ? n : 1;
}
static void default_request(cam_t *c)
{
    if (!c->request.generation) {
        c->request = (usbx_camera_request_t){640, 480, UVC_INTERVAL_100NS, 1, 1, false, 0};
        c->accepting = true;
    }
}
static void release(int cam, const uint8_t *buf)
{
    taskENTER_CRITICAL(&s_mux);
    usbx_jpeg_done_t done = s_done;
    void *ctx = s_done_ctx;
    taskEXIT_CRITICAL(&s_mux);
    if (buf && done)
        done(cam, (uint8_t *)buf, ctx);
}
void usbx_camera_set_done(usbx_jpeg_done_t done, void *ctx)
{
    taskENTER_CRITICAL(&s_mux);
    s_done_ctx = ctx;
    s_done = done;
    taskEXIT_CRITICAL(&s_mux);
}
void usbx_camera_set_prepare(usbx_camera_prepare_t prepare, void *ctx)
{
    taskENTER_CRITICAL(&s_mux);
    s_prepare = prepare;
    s_prepare_ctx = ctx;
    taskEXIT_CRITICAL(&s_mux);
}
bool usbx_camera_get_request(int cam, usbx_camera_request_t *out)
{
    if (cam < 0 || cam >= USBX_CAMS || !out)
        return false;
    taskENTER_CRITICAL(&s_mux);
    default_request(&s_cam[cam]);
    *out = s_cam[cam].request;
    taskEXIT_CRITICAL(&s_mux);
    return true;
}
void usbx_camera_withdraw(int cam)
{
    if (cam < 0 || cam >= USBX_CAMS)
        return;
    taskENTER_CRITICAL(&s_mux);
    s_cam[cam].withdraw = true;
    taskEXIT_CRITICAL(&s_mux);
}
/* USB owner only. Clear references before callbacks. Legacy Sign keeps its
 * cached still across reset/COMMIT; cancelled explicit loans are drained.
 */
static void cancel(int cam, bool reset, bool preserve_sign)
{
    cam_t *c = &s_cam[cam];
    taskENTER_CRITICAL(&s_mux);
    default_request(c);
    frame_t old = c->cur, sending = c->sending;
    c->sending = (frame_t){0};
    c->cur = (frame_t){0};
    c->wire_size = c->copied = 0;
    c->request.generation = next_generation(c->request.generation);
    c->withdraw = false;
    if (reset) {
        c->request.committed = false;
        c->fps = 0;
        c->frames = 0;
        if (cam == 0)
            c->accepting = false;
    }
    if (preserve_sign && cam == 1 && old.legacy) {
        old.generation = c->request.generation;
        c->cur = old;
        old.data = NULL;
    }
    const uint8_t *kept = c->cur.data;
    taskEXIT_CRITICAL(&s_mux);
    if (sending.data && sending.data != kept && sending.data != old.data)
        release(cam, sending.data);
    release(cam, old.data);
}
void usbx_video_reset(void)
{
    for (int i = 0; i < USBX_CAMS; i++)
        cancel(i, true, true);
    taskENTER_CRITICAL(&s_mux);
    s_suspended = false;
    taskEXIT_CRITICAL(&s_mux);
}
void usbx_video_suspend(bool suspended)
{
    int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&s_mux);
    if (suspended && !s_suspended) {
        s_suspend_us = now;
    } else if (!suspended && s_suspended) {
        int64_t elapsed = now - s_suspend_us;
        for (int i = 0; i < USBX_CAMS; ++i) {
            cam_t *c = &s_cam[i];
            if (!c->request.committed) continue;
            c->commit_us += elapsed;
            c->last_done_us += elapsed;
            c->last_payload_us += elapsed;
            c->next_us += elapsed;
            c->send_started_us += elapsed;
        }
        s_fps_t0 += elapsed;
        s_log_t0 += elapsed;
    }
    s_suspended = suspended;
    taskEXIT_CRITICAL(&s_mux);
}
void usbx_video_prepare(void)
{
    usbx_camera_caps_t caps = {0};
    taskENTER_CRITICAL(&s_mux);
    usbx_camera_prepare_t cb = s_prepare;
    void *ctx = s_prepare_ctx;
    taskEXIT_CRITICAL(&s_mux);
    esp_err_t err = cb ? cb(ctx, &caps) : ESP_ERR_NOT_FOUND;
    bool ov = caps.sensor == USBX_CAMERA_SENSOR_OV3640 && caps.width == 2048 && caps.height == 1536;
    bool sc = caps.sensor == USBX_CAMERA_SENSOR_SC101IOT && caps.width == 1280 && caps.height == 720;
    if (err != ESP_OK || !(ov || sc) || caps.interval_100ns < 333333 || caps.interval_100ns > 10000000 ||
        !caps.max_frame_bytes || caps.max_frame_bytes > 8u * 1024u * 1024u) {
        caps = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_NONE, 640, 480, UVC_INTERVAL_100NS, VGA_MAX_FRAME};
        ESP_LOGW(TAG, "native camera unavailable; publishing VGA compatibility only");
    }
    usbx_desc_camera_caps(&caps);
    taskENTER_CRITICAL(&s_mux);
    s_caps = caps;
    cam_t *c = &s_cam[0];
    default_request(c);
    c->request.width = 640;
    c->request.height = 480;
    c->request.interval_100ns = caps.sensor == USBX_CAMERA_SENSOR_SC101IOT
                                  ? UVC_SC_VGA_INTERVAL_100NS : UVC_INTERVAL_100NS;
    c->request.frame_index = caps.sensor != USBX_CAMERA_SENSOR_NONE ? 2 : 1;
    c->request.committed = false;
    c->accepting = true;
    taskEXIT_CRITICAL(&s_mux);
}
static bool offer(int cam, const uint8_t *jpeg, size_t size, size_t capacity, uint32_t generation, bool legacy)
{
    if (cam < 0 || cam >= USBX_CAMS || !jpeg)
        return false;
    cam_t *c = &s_cam[cam];
    taskENTER_CRITICAL(&s_mux);
    default_request(c);
    if (jpeg == c->cur.data || jpeg == c->sending.data) {
        taskEXIT_CRITICAL(&s_mux);
        return true;
    }
    uint32_t limit = cam == 0 && c->request.frame_index == 1 && s_caps.sensor != USBX_CAMERA_SENSOR_NONE
                         ? s_caps.max_frame_bytes
                         : VGA_MAX_FRAME;
    bool accepted = size && size <= capacity && size <= limit && size < UINT32_MAX && c->accepting &&
                    !c->withdraw && generation == c->request.generation;
    const uint8_t *old = NULL;
    if (accepted) {
        old = c->cur.data;
        c->cur = (frame_t){jpeg, size, generation, legacy};
        if (old == c->sending.data)
            old = NULL;
    }
    taskEXIT_CRITICAL(&s_mux);
    release(cam, accepted ? old : jpeg);
    return accepted;
}
bool usbx_camera_offer_frame(int cam, const uint8_t *jpeg, size_t size, size_t capacity, uint32_t generation)
{
    return offer(cam, jpeg, size, capacity, generation, false);
}
void usbx_camera_offer(int cam, uint8_t *jpeg, size_t size)
{
    usbx_camera_request_t request;
    if (!usbx_camera_get_request(cam, &request))
        return;
    if (request.width != 640 || request.height != 480) {
        release(cam, jpeg);
        return;
    }
    (void)offer(cam, jpeg, size, size, request.generation, cam == 1);
}
bool usbx_camera_streaming(int cam)
{
    if (cam < 0 || cam >= USBX_CAMS || g_usbx_desc_mode != USBX_CAMERA)
        return false;
    taskENTER_CRITICAL(&s_mux);
    const cam_t *c = &s_cam[cam];
    int64_t seen = c->last_done_us > c->commit_us ? c->last_done_us : c->commit_us;
    if (c->last_payload_us > seen)
        seen = c->last_payload_us;
    /* Capture owners retain their loans while the USB link sleeps. Suspending
     * must not age a live stream into the normal stopped-host withdrawal. */
    int64_t now = s_suspended ? s_suspend_us : esp_timer_get_time();
    bool on = c->request.committed && now - seen < STALE_US;
    taskEXIT_CRITICAL(&s_mux);
    return on;
}
static void drop_sending(int cam)
{
    cam_t *c = &s_cam[cam];
    taskENTER_CRITICAL(&s_mux);
    const uint8_t *old = c->sending.data;
    c->sending = (frame_t){0};
    c->wire_size = c->copied = 0;
    if (old == c->cur.data)
        old = NULL;
    taskEXIT_CRITICAL(&s_mux);
    release(cam, old);
}
static size_t wire_size(const cam_t *c, size_t size)
{
    size_t data = c->payload > HDR_LEN ? c->payload - HDR_LEN : 0;
    size_t rem = data ? size % data : 0;
    return size + (rem && (rem + HDR_LEN) % UVC_EP_SIZE == 0);
}
void usbx_video_poll(void)
{
    for (int i = 0; i < USBX_CAMS; i++) {
        taskENTER_CRITICAL(&s_mux);
        bool withdraw = s_cam[i].withdraw;
        taskEXIT_CRITICAL(&s_mux);
        if (withdraw)
            cancel(i, false, false);
    }
    if (g_usbx_desc_mode != USBX_CAMERA || tud_suspended())
        return;
    int64_t now = esp_timer_get_time();
    for (int i = 0; i < USBX_CAMS; i++) {
        cam_t *c = &s_cam[i];
        if (!c->request.committed || c->sending.data || now < c->next_us ||
            !tud_video_n_streaming(swap_fn(i), 0))
            continue;
        taskENTER_CRITICAL(&s_mux);
        c->sending = c->cur;
        c->wire_size = wire_size(c, c->sending.size);
        c->copied = 0;
        bool empty = !c->sending.data;
        taskEXIT_CRITICAL(&s_mux);
        if (empty)
            continue;
        c->send_started_us = now;
        if (!tud_video_n_frame_xfer(swap_fn(i), 0, NULL, c->wire_size)) {
            drop_sending(i);
            continue;
        }
        c->log_bytes += c->wire_size;
        c->next_us += c->interval_us;
        if (c->next_us < now)
            c->next_us = now;
    }
    if (now - s_fps_t0 >= 1000000) {
        taskENTER_CRITICAL(&s_mux);
        for (int i = 0; i < USBX_CAMS; i++) {
            s_cam[i].fps = (uint8_t)(s_cam[i].frames > 255 ? 255 : s_cam[i].frames);
            s_cam[i].frames = 0;
        }
        taskEXIT_CRITICAL(&s_mux);
        s_fps_t0 = now;
    }
    if (now - s_log_t0 >= 5000000) {
        for (int i = 0; i < USBX_CAMS; i++) {
            cam_t *c = &s_cam[i];
            if (c->log_frames)
                ESP_LOGI(TAG, "camera %d: %lu frames, %lu bytes average, USB %lu/%lu us avg/max, payload %u",
                         i + 1, (unsigned long)c->log_frames, (unsigned long)(c->log_bytes / c->log_frames),
                         (unsigned long)(c->log_send_us / c->log_frames),
                         (unsigned long)c->log_send_max_us, c->payload);
            c->log_frames = c->log_bytes = 0;
            c->log_send_us = c->log_send_max_us = 0;
        }
        s_log_t0 = now;
    }
}
void usbx_video_state(usbx_state_t *out)
{
    for (int i = 0; i < USBX_CAMS; i++) {
        out->cam_streaming[i] = usbx_camera_streaming(i);
        taskENTER_CRITICAL(&s_mux);
        out->cam_fps[i] = out->cam_streaming[i] ? s_cam[i].fps : 0;
        taskEXIT_CRITICAL(&s_mux);
    }
}
int tud_video_commit_cb(uint_fast8_t ctl_idx, uint_fast8_t stm_idx, const video_probe_and_commit_control_t *p)
{
    if (ctl_idx >= USBX_CAMS || stm_idx != 0 || !p || p->bFormatIndex != 1)
        return VIDEO_ERROR_OUT_OF_RANGE;
    int cam = swap_fn((int)ctl_idx);
    bool native = cam == 0 && s_caps.sensor != USBX_CAMERA_SENSOR_NONE && p->bFrameIndex == 1;
    bool vga = p->bFrameIndex == (cam == 0 && s_caps.sensor != USBX_CAMERA_SENSOR_NONE ? 2 : 1);
    if (!native && !vga)
        return VIDEO_ERROR_OUT_OF_RANGE;
    uint32_t interval = native ? s_caps.interval_100ns
                              : cam == 0 && s_caps.sensor == USBX_CAMERA_SENSOR_SC101IOT
                                    ? UVC_SC_VGA_INTERVAL_100NS : UVC_INTERVAL_100NS;
    if ((p->dwFrameInterval && p->dwFrameInterval != interval) || p->dwMaxPayloadTransferSize <= HDR_LEN ||
        p->dwMaxPayloadTransferSize > CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE)
        return VIDEO_ERROR_OUT_OF_RANGE;
    usbd_edpt_stall(BOARD_TUD_RHPORT, k_ep[ctl_idx]);
    usbd_edpt_clear_stall(BOARD_TUD_RHPORT, k_ep[ctl_idx]);
    usbd_edpt_release(BOARD_TUD_RHPORT, k_ep[ctl_idx]);
    cancel(cam, true, true);
    cam_t *c = &s_cam[cam];
    taskENTER_CRITICAL(&s_mux);
    c->request.width = native ? s_caps.width : 640;
    c->request.height = native ? s_caps.height : 480;
    c->request.frame_index = p->bFrameIndex;
    c->request.interval_100ns = interval;
    c->request.committed = true;
    c->request.commit_id = next_generation(c->request.commit_id);
    c->accepting = true;
    c->interval_us = interval / 10;
    c->payload = (uint16_t)p->dwMaxPayloadTransferSize;
    c->commit_us = c->next_us = esp_timer_get_time();
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "camera %d commit: %ux%u, frame %u, generation %lu", cam, c->request.width, c->request.height,
             c->request.frame_index, (unsigned long)c->request.generation);
    return VIDEO_ERROR_NONE;
}
void tud_video_prepare_payload_cb(uint_fast8_t ctl_idx, uint_fast8_t stm_idx, tud_video_payload_request_t *rq)
{
    if (!rq || !rq->buf || !rq->length)
        return;
    if (ctl_idx >= USBX_CAMS || stm_idx != 0) {
        memset(rq->buf, 0, rq->length);
        return;
    }
    cam_t *c = &s_cam[swap_fn((int)ctl_idx)];
    if (!c->sending.data || rq->offset >= c->wire_size) {
        memset(rq->buf, 0, rq->length);
        return;
    }
    size_t n = rq->offset < c->sending.size ? c->sending.size - rq->offset : 0;
    if (n > rq->length)
        n = rq->length;
    if (n)
        memcpy(rq->buf, c->sending.data + rq->offset, n);
    if (n < rq->length)
        memset((uint8_t *)rq->buf + n, 0, rq->length - n);
    size_t end = rq->offset + rq->length;
    if (rq->offset == c->copied)
        c->copied = end > c->wire_size ? c->wire_size : end;
    /* TinyUSB prepares offset zero before queueing its first IN transfer.
     * Only a continuation proves the previous payload reached the host. */
    if (n && rq->offset > 0 && c->sending.generation == c->request.generation) {
        taskENTER_CRITICAL(&s_mux);
        if (c->request.committed)
            c->last_payload_us = s_suspended ? s_suspend_us : esp_timer_get_time();
        taskEXIT_CRITICAL(&s_mux);
    }
}
void tud_video_frame_xfer_complete_cb(uint_fast8_t ctl_idx, uint_fast8_t stm_idx)
{
    if (ctl_idx >= USBX_CAMS || stm_idx != 0)
        return;
    int cam = swap_fn((int)ctl_idx);
    cam_t *c = &s_cam[cam];
    taskENTER_CRITICAL(&s_mux);
    bool completed = c->sending.data && c->copied == c->wire_size;
    /* A queued completion may outlive withdrawal/reset. Only a complete frame
     * from the current COMMIT proves that the host consumed image bytes. */
    if (completed && c->request.committed && c->sending.generation == c->request.generation) {
        c->last_done_us = s_suspended ? s_suspend_us : esp_timer_get_time();
        unsigned elapsed = (unsigned)(c->last_done_us - c->send_started_us);
        c->log_send_us += elapsed;
        if (elapsed > c->log_send_max_us)
            c->log_send_max_us = elapsed;
        c->frames++;
        c->log_frames++;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (completed)
        drop_sending(cam);
}
