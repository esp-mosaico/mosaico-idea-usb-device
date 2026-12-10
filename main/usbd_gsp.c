// SPDX-License-Identifier: Apache-2.0
#include "usbd_gsp.h"

#include <stdatomic.h>
#include <string.h>

#include "app_display.h"
#include "esp_app_desc.h"
#include "esp_gsp_debug.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "iris_ota_support.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "main_binds.h" /* Generated from ui/main.json. */
#include "usbd_board.h"
#include "usbd_cam.h"
#include "usbd_net.h"
#include "usbd_ui.h"
#include "usbx_core.h"
#include "usbx_audio.h"
#include "usbx_display.h"
#include "usbx_hid.h"
#include "usbx_storage.h"
#include "usbd_storage.h"

static const char *TAG = "usbd_gsp";
_Static_assert((int)PM_STORAGE == (int)USBX_STORAGE && (int)PM__COUNT == (int)USBX__COUNT,
               "UI and USB mode IDs must stay aligned");
_Static_assert((int)PK_COPY == (int)USBX_KEY_COPY && (int)PK_CUT == (int)USBX_KEY_CUT &&
                   (int)PK_BACKSPACE == (int)USBX_KEY_BACKSPACE && (int)PK__COUNT == (int)USBX_KEY__COUNT,
               "UI and HID action IDs must stay aligned");

/* ESP-Iris pointer RPC (service 0x1001 method 1, 12-byte message) that the
 * Gateway's POST /v1/devices/{id}/input sends; same contract as Cloudling. */
#define POINTER_SERVICE_ID 0x1001U
#define POINTER_METHOD_ID 1U
#define POINTER_MESSAGE_SIZE 12U
#define TICK_MS 16
#define UAC_RATE_KHZ 48

typedef struct {
    int16_t x, y;
    bool pressed;
} pointer_sample_t;

static struct {
    esp_gsp_handle_t ui;
    uint16_t *fb;
    usbd_app_t *app;
    usbd_fake_t *fake;
    usbd_platform_t fake_pf;
    QueueHandle_t remote;
    QueueHandle_t boot; /* Boot key edges (bool down) */
    atomic_bool ai_pending, net_stop;
    bool mic_muted, spk_muted;
    char device[20], firmware[32];
    /* DISPLAY */
    uint16_t *held; /* render task: PC frame painted under the UI while the back hint shows */
    bool pushing;   /* render task: the canvas shows pushed PC frames instead of draw() */
    SemaphoreHandle_t vlock;
    bool direct;    /* under vlock: the USB task pushes frames as they complete */
    uint16_t *last; /* render task: newest pushed frame GSP has finished with (what the panel shows) */
    atomic_uint pushes;
    atomic_uint render_frames, render_total_us, render_last_us, render_max_us;
    atomic_uint ticks, tick_interval_ms, tick_interval_max_ms;
    uint32_t tick_ms;
    uint32_t push_log_ms, display_render_count;
    /* screenshots */
    _Atomic(uint16_t *) snap_dst;
    SemaphoreHandle_t snap_done;
    UBaseType_t stack_free_min;
} s = {.stack_free_min = UINT32_MAX};

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ---- platform -------------------------------------------------------------
 * Real: USB identity/link, DISPLAY (udisp frames + touch), AUDIO (UAC2 on
 * ES8311), CAMERA (two UVC streams), INPUT (HID), NETWORK (NCM bridged to the
 * Wi-Fi station), board services. Bluetooth HCI is not built: its switch
 * stays off. */
static void pf_snapshot(void *ctx, usbd_snapshot_t *out)
{
    s.fake_pf.snapshot(s.fake_pf.ctx, out);
    usbd_net_snapshot(out);
    usbx_state_t u;
    usbx_get_state(&u);
    out->ready_mask = 0;
    for (int m = 0; m < PM__COUNT; m++) {
        if (usbx_supported((usbx_mode_t)m)) {
            out->ready_mask |= (uint8_t)(1u << m);
        }
    }
    out->mode = (usbd_mode_t)u.mode;
    out->link = (usbd_link_t)u.link;
    out->display_streaming = u.display_streaming;
    out->display_fps = u.display_fps;
    out->audio_playing = u.playing;
    out->mic_live = u.mic_open;
    out->volume = u.volume;
    out->rate_khz = UAC_RATE_KHZ;
    out->mic_muted = s.mic_muted;
    out->spk_muted = s.spk_muted;
    memcpy(out->bands, u.bands, sizeof(out->bands));
    for (int i = 0; i < USBX_CAMS; i++) {
        out->cam_streaming[i] = u.cam_streaming[i];
        out->cam_fps[i] = u.cam_fps[i];
    }
    out->cam_module = usbd_cam_module();
    out->cam_live = usbd_cam_live_cells(out->cam_cells);
    usbd_cam_snapshot(out);
    out->sign = usbd_cam_sign();
    usbd_net_clock(out->clock, sizeof(out->clock));
    snprintf(out->device, sizeof(out->device), "%s", s.device);
    snprintf(out->firmware, sizeof(out->firmware), "%s", s.firmware);
    usbd_net_ip(out->dev_ip, sizeof(out->dev_ip));
    out->dev_link_state = (uint8_t)usbd_net_state();
    out->brightness = usbd_board_brightness();
    out->storage_ready = u.storage_ready;
    out->storage_ejected = u.storage_ejected;
    out->storage_error = u.storage_error;
    out->storage_prevent_removal = u.storage_prevent_removal;
    out->storage_blocks = u.storage_blocks;
    out->storage_read_bytes = u.storage_read_bytes;
    out->storage_written_bytes = u.storage_written_bytes;
}

/* The application composes a generic USB block backend with NAND storage.
 * Neither component owns the other component's filesystem or USB lifecycle. */
static esp_err_t disk_open(void *ctx, uint32_t *blocks) { (void)ctx; return usbd_storage_open(blocks); }
static esp_err_t disk_read(void *ctx, uint64_t offset, void *buffer, size_t length)
{ (void)ctx; return usbd_storage_read(offset, buffer, length); }
static esp_err_t disk_write(void *ctx, uint64_t offset, const void *buffer, size_t length)
{ (void)ctx; return usbd_storage_write(offset, buffer, length); }
static esp_err_t disk_sync(void *ctx) { (void)ctx; return usbd_storage_sync(); }
static esp_err_t disk_close(void *ctx) { (void)ctx; return usbd_storage_close(); }

/* NETWORK takes over the board's own Wi-Fi link (ESP-Iris), so it starts only
 * from a tap and is never the mode PORT comes back as. */
static usbd_mode_t boot_mode(void)
{
    int last = usbd_board_mode();
    return usbx_supported((usbx_mode_t)last) && last != PM_NETWORK ? (usbd_mode_t)last : PM_AUDIO;
}

static void pf_switch(void *ctx, usbd_mode_t mode)
{
    if (mode != PM_NONE && !usbx_supported((usbx_mode_t)mode)) {
        return;
    }
    if (mode != PM_NETWORK) {
        usbd_net_share(false);
    }
    if (usbx_switch((usbx_mode_t)mode) == ESP_OK && mode != PM_NONE) {
        if (mode == PM_NETWORK) {
            usbd_net_share(true);
        }
        usbd_cam_selected(mode == PM_CAMERA);
        if (mode != PM_NETWORK)
            usbd_board_save_mode((int)mode);
    }
}

/* USB task */
static void on_net_stop(void *ctx)
{
    atomic_store(&s.net_stop, true);
}

static void pf_mute(void *ctx, bool mic, bool muted)
{
    if (mic) {
        s.mic_muted = muted;
    } else {
        s.spk_muted = muted;
    }
    usbx_set_local_mute(mic, muted);
}

static void pf_set_sign(void *ctx, usbd_sign_t sign)
{
    usbd_cam_set_sign(sign);
    usbd_board_save_sign(sign);
}

static void pf_sign_changed(void *ctx)
{
    usbd_cam_sign_changed();
}

static void pf_enter_vibe(void *ctx)
{
    /* Same path as the Gateway's enter-Recovery RPC: Vibe Mode brings up its
     * own USB ESP-Iris link for reinstalling. */
    esp_err_t err = iris_ota_support_enter_recovery();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "enter Vibe Mode failed (%s)", esp_err_to_name(err));
    }
}

static void pf_mouse(void *ctx, int dx, int dy, int wheel, uint8_t buttons)
{
    usbx_hid_mouse(dx, dy, wheel, buttons);
}

static void pf_key(void *ctx, usbd_key_t key, bool mac, bool down)
{
    usbx_hid_key((usbx_key_t)key, mac, down);
}

static void pf_haptic(void *ctx)
{
    usbd_board_haptic();
}

static uint8_t pf_fingers(void *ctx)
{
    return app_display_touch_fingers();
}

static void pf_picture(void *ctx, pg_t *g)
{
    if (!s.held) {
        return;
    }
    prect_t c = prect_intersect(g->clip, prect(0, 0, PG_W, PG_H));
    for (int y = c.y; y < c.y + c.h; y++) {
        memcpy(g->px + (size_t)y * g->stride + c.x, s.held + (size_t)y * PG_W + c.x, (size_t)c.w * 2);
    }
}

static void pf_display_touch(void *ctx, int x, int y, bool down)
{
    usbx_display_touch(x, y, down);
}

static void pf_display_right_button(void *ctx, bool down)
{
    usbx_display_right_button(down);
}

static void pf_wifi_scan(void *ctx)
{
    usbd_net_scan();
}

static int pf_wifi_list(void *ctx, usbd_ap_t *out, int max)
{
    return usbd_net_list(out, max);
}

static void pf_wifi_join(void *ctx, const char *ssid, const char *password)
{
    usbd_net_join(ssid, password);
}

static void pf_wifi_forget(void *ctx)
{
    usbd_net_forget();
}
static void pf_wifi_cancel(void *ctx)
{
    usbd_net_cancel();
}
static void pf_wifi_reconnect(void *ctx)
{
    usbd_net_reconnect();
}
static bool pf_input_load(void *ctx, usbd_input_prefs_t *prefs)
{
    (void)ctx;
    if (!prefs) {
        return false;
    }
    usbd_input_prefs_default(prefs);
    usbd_input_prefs_t stored;
    if (!usbd_board_blob_load("input_v1", &stored, sizeof(stored))) {
        return false;
    }
    usbd_input_prefs_normalize(&stored);
    *prefs = stored;
    return true;
}
static bool pf_input_save(void *ctx, const usbd_input_prefs_t *prefs)
{
    (void)ctx;
    if (!usbd_input_prefs_valid(prefs)) {
        return false;
    }
    return usbd_board_blob_save("input_v1", prefs, sizeof(*prefs));
}
static bool pf_camera_picture(void *ctx, pg_t *g, prect_t r)
{
    return usbd_cam_paint_preview(g, r);
}
static void pf_camera_control(void *ctx, usbd_camera_control_t control, int value)
{
    usbd_cam_control(control, value);
}

static void pf_brightness(void *ctx, uint8_t pct)
{
    usbd_board_set_brightness(pct);
}

static void pf_lang(void *ctx, usbd_lang_t lang)
{
    usbd_board_save_lang(lang);
}

/* ---- GSP callbacks (render task) ----------------------------------------- */
static void flush(void)
{
    int64_t start = esp_timer_get_time();
    prect_t d = usbd_app_render(s.app);
    if (prect_empty(d)) {
        return;
    }
    unsigned elapsed = (unsigned)(esp_timer_get_time() - start);
    atomic_fetch_add(&s.render_frames, 1);
    atomic_fetch_add(&s.render_total_us, elapsed);
    atomic_store(&s.render_last_us, elapsed);
    unsigned old = atomic_load(&s.render_max_us);
    while (old < elapsed && !atomic_compare_exchange_weak(&s.render_max_us, &old, elapsed)) {}
    gsp_rect_t r = {d.x, d.y, d.x + d.w - 1, d.y + d.h - 1};
    esp_gsp_err_t err = esp_gsp_canvas_invalidate_dirty(s.ui, GSP_BIND_SURFACE, r);
    if (err != ESP_GSP_OK) {
        ESP_LOGW(TAG, "invalidate failed (%d)", err);
    }
}

static void draw(const esp_gsp_canvas_surface_t *sf, void *ctx)
{
    if (!sf || !sf->pixels || sf->pixel_format != ESP_GSP_CANVAS_PIXEL_RGB565) {
        return;
    }
    for (unsigned y = 0; y < sf->height; y++) {
        memcpy((uint8_t *)sf->pixels + (size_t)y * sf->stride_bytes, s.fb + (size_t)(sf->y + y) * PG_W + sf->x,
               (size_t)sf->width * 2);
    }
}

/* Render task, once GSP no longer reads the frame. */
static void on_frame_shown(void *ctx)
{
    if (!s.pushing) {
        usbx_display_release(ctx);
        return;
    }
    usbx_display_release(s.last);
    s.last = ctx;
}

static bool push(uint16_t *f)
{
    if (esp_gsp_canvas_try_push(s.ui, GSP_BIND_SURFACE, f, PG_W * 2, on_frame_shown, f) != ESP_GSP_OK) {
        return false;
    }
    atomic_fetch_add(&s.pushes, 1);
    return true;
}

/* USB task: a frame that completes while the PC picture is full screen goes
 * to the canvas at once; waiting for the next tick (20 ms at the 100 Hz RTOS
 * tick) misses refresh periods. */
static bool frame_sink(uint16_t *f, void *ctx)
{
    bool taken = false;
    xSemaphoreTake(s.vlock, portMAX_DELAY);
    if (s.direct) {
        taken = push(f);
        if (!taken) {
            usbx_display_release(f);
            taken = true;
        }
    }
    xSemaphoreGive(s.vlock);
    return taken;
}

static void set_direct(bool on)
{
    xSemaphoreTake(s.vlock, portMAX_DELAY);
    s.direct = on;
    if (!on) {
        /* Inside the lock: no USB-task push can queue behind the callback. */
        esp_gsp_canvas_set_draw_cb(s.ui, GSP_BIND_SURFACE, draw, NULL);
    }
    xSemaphoreGive(s.vlock);
}

/* DISPLAY live: while the back hint shows, the newest PC frame is painted
 * under the UI; after that frames go straight to the canvas (no UI render, no
 * extra copy). Leaving the live view gives the canvas back to draw(). */
static void video(uint32_t now)
{
    usbd_video_t v = usbd_app_video(s.app);
    uint16_t *f = usbx_display_take();
    if (v == PV_FULL) {
        if (!f && !s.pushing) {
            /* the frame under the hint, shown again without it */
            f = s.held;
            s.held = NULL;
        }
        if (f && !push(f)) {
            usbx_display_release(f);
        } else if (f && !s.pushing) {
            s.pushing = true;
            set_direct(true);
        }
        usbx_display_release(s.held);
        s.held = NULL;
    } else {
        if (s.pushing) {
            s.pushing = false;
            set_direct(false);
            usbx_display_release(s.last);
            s.last = NULL;
            usbd_app_invalidate(s.app);
        }
        if (v == PV_OVERLAY && f) {
            usbx_display_release(s.held);
            s.held = f;
            usbd_app_invalidate(s.app);
        } else {
            usbx_display_release(f);
            if (v == PV_UI) {
                usbx_display_release(s.held);
                s.held = NULL;
            }
        }
    }
    if (now - s.push_log_ms >= 5000) {
        unsigned n = atomic_exchange(&s.pushes, 0);
        uint32_t rendered = esp_gsp_frame_count(s.ui);
        if (n) {
            ESP_LOGI(TAG, "PC frames: accepted %u, rendered %lu in %lu ms", n,
                     (unsigned long)(rendered - s.display_render_count), (unsigned long)(now - s.push_log_ms));
        }
        s.display_render_count = rendered;
        s.push_log_ms = now;
    }
}

static bool intercept(esp_gsp_handle_t ui, int32_t x, int32_t y, bool pressed, void *ctx)
{
    usbd_app_pointer(s.app, (int)x, (int)y, pressed, now_ms());
    if (!s.pushing) {
        flush();
    }
    return true;
}

static void tick(esp_gsp_handle_t ui, void *ctx)
{
    uint32_t now = now_ms();
    if (s.tick_ms) {
        unsigned interval = now - s.tick_ms;
        atomic_store(&s.tick_interval_ms, interval);
        unsigned old = atomic_load(&s.tick_interval_max_ms);
        while (old < interval && !atomic_compare_exchange_weak(&s.tick_interval_max_ms, &old, interval)) {}
    }
    s.tick_ms = now;
    atomic_fetch_add(&s.ticks, 1);
    pointer_sample_t p;
    /* One remote sample per tick so a quick press and release stay two events. */
    if (s.remote && xQueueReceive(s.remote, &p, 0) == pdTRUE) {
        usbd_app_pointer(s.app, p.x, p.y, p.pressed, now);
    }
    if (atomic_exchange(&s.ai_pending, false)) {
        usbd_app_key_ai(s.app, now);
    }
    bool boot_down;
    while (xQueueReceive(s.boot, &boot_down, 0) == pdTRUE) {
        usbd_app_key_boot(s.app, boot_down, now);
    }
    if (atomic_exchange(&s.net_stop, false)) {
        usbx_state_t u;
        usbx_get_state(&u);
        if (u.mode == USBX_NETWORK) {
            /* back to the function used before, on HOME */
            pf_switch(NULL, boot_mode());
            for (int depth = 0; depth < 20 && strcmp(usbd_app_page_name(s.app), "home") != 0; ++depth) {
                usbd_app_key_ai(s.app, now);
            }
        }
    }
    usbd_fake_tick(s.fake, now);
    usbd_app_tick(s.app, now);
    usbd_cam_ui_tick(s.app, now);
    video(now);
    if (!s.pushing) {
        flush();
    }
    UBaseType_t stack_free = uxTaskGetStackHighWaterMark(NULL);
    if (stack_free < s.stack_free_min) {
        s.stack_free_min = stack_free;
        ESP_LOGI(TAG, "render task stack: %u bytes never used", (unsigned)stack_free);
    }
    uint16_t *dst = atomic_exchange(&s.snap_dst, NULL);
    if (dst) {
        const uint16_t *src = s.pushing && s.last ? s.last : s.fb;
        memcpy(dst, src, (size_t)PG_W * PG_H * sizeof(uint16_t));
        xSemaphoreGive(s.snap_done);
    }
}

esp_err_t usbd_gsp_snapshot(uint16_t *dst, uint32_t timeout_ms)
{
    ESP_RETURN_ON_FALSE(dst && s.snap_done, ESP_ERR_INVALID_STATE, TAG, "snapshot");
    xSemaphoreTake(s.snap_done, 0);
    atomic_store(&s.snap_dst, dst);
    if (xSemaphoreTake(s.snap_done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        return ESP_OK;
    }
    if (atomic_exchange(&s.snap_dst, NULL)) {
        return ESP_ERR_TIMEOUT;
    }
    /* The render task took the request just now: let it finish writing dst. */
    xSemaphoreTake(s.snap_done, portMAX_DELAY);
    return ESP_OK;
}

static void on_ai(void *ctx)
{
    atomic_store(&s.ai_pending, true);
}

static void on_boot(bool down, void *ctx)
{
    xQueueSend(s.boot, &down, 0);
}

static int16_t clamp_axis(int16_t v)
{
    return v < 0 ? 0 : v > 479 ? 479 : v;
}

static esp_err_t pointer_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap, size_t *size, void *ctx)
{
    if (!req || !req->payload || !resp || !size) {
        return ESP_ERR_INVALID_ARG;
    }
    if (req->payload_size != POINTER_MESSAGE_SIZE || cap < POINTER_MESSAGE_SIZE || req->payload[0] > 2) {
        return ESP_ERR_INVALID_SIZE;
    }
    const pointer_sample_t p = {
        .x = clamp_axis((int16_t)((uint16_t)req->payload[2] | ((uint16_t)req->payload[3] << 8))),
        .y = clamp_axis((int16_t)((uint16_t)req->payload[4] | ((uint16_t)req->payload[5] << 8))),
        .pressed = req->payload[0] != 2,
    };
    if (!s.remote || xQueueSend(s.remote, &p, 0) != pdTRUE) {
        return ESP_FAIL;
    }
    memcpy(resp, req->payload, POINTER_MESSAGE_SIZE);
    *size = POINTER_MESSAGE_SIZE;
    return ESP_OK;
}

static esp_err_t storage_diagnostics_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap, size_t *size,
                                         void *ctx)
{
    (void)ctx;
    if (!req || !resp || !size || req->payload_size) return ESP_ERR_INVALID_ARG;
    *size = 0;
    int written = usbd_storage_diagnostics((char *)resp, cap);
    if (written < 0 || (size_t)written >= cap) return ESP_ERR_INVALID_SIZE;
    *size = (size_t)written;
    return ESP_OK;
}

static esp_err_t camera_diagnostics_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap, size_t *size,
                                        void *ctx)
{
    (void)ctx;
    if (!req || !resp || !size || req->payload_size)
        return ESP_ERR_INVALID_ARG;
    *size = 0;
    int written = usbd_cam_diagnostics((char *)resp, cap);
    if (written < 0 || (size_t)written >= cap)
        return ESP_ERR_INVALID_SIZE;
    *size = (size_t)written;
    return ESP_OK;
}

static esp_err_t camera_preview_mode_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap, size_t *size,
                                         void *ctx)
{
    (void)ctx;
    if (req && !req->payload_size && resp && size && cap) {
        int written = usbd_cam_paint_diagnostics((char *)resp, cap);
        if (written < 1 || (size_t)written >= cap)
            return ESP_ERR_INVALID_SIZE;
        size_t offset = (size_t)written - 1;
        int extra = snprintf((char *)resp + offset, cap - offset,
                             ",\"render\":[%u,%u,%u,%u],\"tick\":[%u,%u,%u]}",
                             atomic_load(&s.render_frames), atomic_load(&s.render_total_us),
                             atomic_load(&s.render_last_us), atomic_load(&s.render_max_us),
                             atomic_load(&s.ticks), atomic_load(&s.tick_interval_ms),
                             atomic_load(&s.tick_interval_max_ms));
        if (extra < 0 || (size_t)extra >= cap - offset)
            return ESP_ERR_INVALID_SIZE;
        *size = offset + (size_t)extra;
        return ESP_OK;
    }
    if (!req || !req->payload || req->payload_size != 1 || req->payload[0] > 8 || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_preview_mode(req->payload[0]);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_buffers_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                            size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !req->payload || req->payload_size != 1 ||
        (req->payload[0] != 1 && req->payload[0] != 2) || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_buffers(req->payload[0]);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_clock_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                         size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !req->payload || req->payload_size != 1 ||
        (req->payload[0] != 1 && req->payload[0] != 2) || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_clock(req->payload[0]);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_phase_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                         size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !req->payload || req->payload_size != 1 || req->payload[0] > 3U || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_phase(req->payload[0]);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_recovery_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                            size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !req->payload || req->payload_size != 1 || req->payload[0] > 1U || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_recovery(req->payload[0] != 0);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_recovery_diagnostics_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                                        size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !resp || !size || req->payload_size)
        return ESP_ERR_INVALID_ARG;
    *size = 0;
    int written = usbd_cam_capture_recovery_diagnostics((char *)resp, cap);
    if (written < 0 || (size_t)written >= cap)
        return ESP_ERR_INVALID_SIZE;
    *size = (size_t)written;
    return ESP_OK;
}

static esp_err_t camera_capture_rate_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                        size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || !req->payload || req->payload_size != 1 ||
        (req->payload[0] != 15U && req->payload[0] != 25U) || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_rate(req->payload[0]);
    resp[0] = req->payload[0];
    *size = 1;
    return ESP_OK;
}

static esp_err_t camera_capture_timing_rpc(const esp_iris_rpc_request_t *req, uint8_t *resp, size_t cap,
                                          size_t *size, void *ctx)
{
    (void)ctx;
    if (!req || req->payload_size || !resp || !size || !cap)
        return ESP_ERR_INVALID_ARG;
    usbd_cam_capture_timing_request();
    resp[0] = 1;
    *size = 1;
    return ESP_OK;
}

esp_err_t usbd_gsp_start(esp_gsp_handle_t ui)
{
    s.ui = ui;
    s.fb = heap_caps_calloc(PG_W * PG_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(s.fb, ESP_ERR_NO_MEM, TAG, "framebuffer");
    usbd_board_device_name(s.device, sizeof(s.device));
    snprintf(s.firmware, sizeof(s.firmware), "%s", esp_app_get_description()->version);
    s.boot = xQueueCreate(8, sizeof(bool));
    ESP_RETURN_ON_FALSE(s.boot, ESP_ERR_NO_MEM, TAG, "Boot key queue");
    /* Load the saved language and brightness before the UI reads them. */
    ESP_RETURN_ON_ERROR(usbd_board_init(on_ai, on_boot, NULL), TAG, "board");

    s.fake = usbd_fake_create();
    ESP_RETURN_ON_FALSE(s.fake, ESP_ERR_NO_MEM, TAG, "fake model");
    usbd_fake_platform(s.fake, &s.fake_pf);
    const usbx_storage_backend_t storage = {
        .open = disk_open, .read = disk_read, .write = disk_write, .sync = disk_sync, .close = disk_close,
    };
    ESP_RETURN_ON_ERROR(usbx_storage_configure(&storage), TAG, "USB storage backend");
    ESP_RETURN_ON_ERROR(usbx_init(), TAG, "USB core");
    if (usbd_cam_init(usbd_board_sign()) != ESP_OK) {
        ESP_LOGW(TAG, "CAMERA pictures unavailable");
    }
    usbd_platform_t pf = s.fake_pf;
    pf.snapshot = pf_snapshot;
    pf.usb_switch = pf_switch;
    pf.set_mute = pf_mute;
    pf.hid_mouse = pf_mouse;
    pf.hid_key = pf_key;
    pf.enter_vibe = pf_enter_vibe;
    pf.haptic = pf_haptic;
    pf.touch_fingers = pf_fingers;
    pf.display_picture = pf_picture;
    pf.display_touch = pf_display_touch;
    pf.display_right_button = pf_display_right_button;
    pf.wifi_scan = pf_wifi_scan;
    pf.wifi_list = pf_wifi_list;
    pf.wifi_join = pf_wifi_join;
    pf.wifi_forget = pf_wifi_forget;
    pf.wifi_cancel = pf_wifi_cancel;
    pf.wifi_reconnect = pf_wifi_reconnect;
    pf.input_load = pf_input_load;
    pf.input_save = pf_input_save;
    pf.camera_picture = pf_camera_picture;
    pf.camera_control = pf_camera_control;
    pf.set_brightness = pf_brightness;
    pf.save_lang = pf_lang;
    pf.set_sign = pf_set_sign;
    pf.sign_changed = pf_sign_changed;
    /* Come back as the function used last time (plug in -> it just works). */
    usbd_cam_selected(boot_mode() == PM_CAMERA);
    usbx_switch((usbx_mode_t)boot_mode());
    usbd_net_set_stop_cb(on_net_stop, NULL);
    s.app = usbd_app_create(&pf, usbd_board_lang(), s.fb, PG_W);
    ESP_RETURN_ON_FALSE(s.app, ESP_ERR_NO_MEM, TAG, "app");
    usbd_app_tick(s.app, now_ms());
    usbd_app_render(s.app);

    s.vlock = xSemaphoreCreateMutex();
    s.snap_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s.vlock && s.snap_done, ESP_ERR_NO_MEM, TAG, "video lock");
    usbx_display_set_sink(frame_sink, NULL);
    s.remote = xQueueCreate(32, sizeof(pointer_sample_t));
    if (!s.remote || esp_iris_rpc_register(POINTER_SERVICE_ID, POINTER_METHOD_ID, pointer_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "remote pointer RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 2, camera_diagnostics_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera diagnostics RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 3, camera_preview_mode_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera preview comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 4, camera_capture_buffers_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera buffer comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 5, camera_capture_clock_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera clock comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 6, camera_capture_phase_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera sensor phase comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 7, camera_capture_recovery_rpc, NULL) != ESP_OK ||
        esp_iris_rpc_register(POINTER_SERVICE_ID, 8, camera_capture_recovery_diagnostics_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera recovery comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 9, camera_capture_rate_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera sensor rate comparison RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 10, camera_capture_timing_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "camera timing diagnostic RPC unavailable");
    }
    if (esp_iris_rpc_register(POINTER_SERVICE_ID, 11, storage_diagnostics_rpc, NULL) != ESP_OK) {
        ESP_LOGW(TAG, "storage timing diagnostic RPC unavailable");
    }
    ESP_RETURN_ON_FALSE(esp_gsp_canvas_set_draw_cb(ui, GSP_BIND_SURFACE, draw, NULL) == ESP_GSP_OK, ESP_FAIL, TAG,
                        "canvas");
    ESP_RETURN_ON_FALSE(esp_gsp_set_input_interceptor(ui, intercept, NULL) == ESP_GSP_OK, ESP_FAIL, TAG, "input");
    ESP_RETURN_ON_FALSE(esp_gsp_timer_create(ui, TICK_MS, tick, NULL) != NULL, ESP_FAIL, TAG, "timer");
    ESP_LOGI(TAG, "PORT UI ready (%s)", s.firmware);
    return ESP_OK;
}
