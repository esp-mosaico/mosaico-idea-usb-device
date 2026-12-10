// SPDX-License-Identifier: Apache-2.0
// DISPLAY mode. The PC sends frames with the udisp vendor protocol of
// Espressif's USB extend-screen driver: a 16-byte header {crc16, type, cmd,
// x, y, width, height, frame_id:10 | payload_total:22} then payload_total
// bytes. Only full-screen RGB565 is shown (the udisp string advertises rgb16);
// anything else is skipped. Panel touches go back as a HID touchscreen
// (Windows) and, once a mirror tool sends an END header with cmd 'P', as
// 8-byte packets on the vendor IN endpoint (macOS ignores HID touchscreens):
// {'T', down, x16, y16, 0, 0} for a touch, {'B', down, 0...} for the right
// mouse button.
#include <stdatomic.h>
#include <string.h>

#include "device/usbd_pvt.h"
#include "usbx_touch_queue.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "usbx_priv.h"

static const char *TAG = "usbx_disp";

#define FRAME_BYTES (USBX_DISPLAY_W * USBX_DISPLAY_H * 2)
/* GSP holds the shown frame and one queued; one waits here, one fills, and
 * the app keeps the last shown one for screenshots. */
#define POOL 5
#define HDR_LEN 16
#define TYPE_RGB565 0
#define TYPE_END 0xFF
#define CMD_TOUCH 'P' /* END: send touches on vendor IN */
#define CMD_QUIT 'Q'  /* END: the host stopped sending */
#define FPS_WINDOW_US 1000000
#define LOG_EVERY_US 5000000

static void service_touches(void);

static struct {
    QueueHandle_t empty;
    _Atomic(uint16_t *) ready;
    /* parser (USB task) */
    uint8_t hdr[HDR_LEN];
    uint8_t hlen;
    uint8_t *cur;
    uint32_t got, skip;
    bool warned;
    /* state */
    volatile bool started, mirror;
    volatile uint16_t fps;
    uint32_t win_frames, log_frames, log_dropped;
    int64_t win_t0, log_t0;
    /* touch */
    usbx_touch_queue_t hid_q, ven_q;
    portMUX_TYPE touch_mux;
    atomic_bool touch_kick;
    usbx_frame_sink_t sink;
    void *sink_ctx;
} d = {.touch_mux = portMUX_INITIALIZER_UNLOCKED};

/* Busy video keeps tud_task_ext() inside its event loop. A deferred event
 * services touch there, without waiting for a quiet spell between frames. */
static void touch_wake(void *ctx)
{
    (void)ctx;
    atomic_store(&d.touch_kick, false);
    service_touches();
}

static void touch_nudge(void)
{
    if (!atomic_exchange(&d.touch_kick, true)) {
        if (!usbx_defer(touch_wake, NULL)) atomic_store(&d.touch_kick, false);
    }
}

static bool touch_pop(usbx_touch_queue_t *q, usbx_touch_sample_t *t)
{
    portENTER_CRITICAL(&d.touch_mux);
    bool have = usbx_touch_queue_pop(q, t);
    portEXIT_CRITICAL(&d.touch_mux);
    return have;
}

void usbx_display_set_sink(usbx_frame_sink_t sink, void *ctx)
{
    portENTER_CRITICAL(&d.touch_mux);
    d.sink_ctx = ctx;
    d.sink = sink;
    portEXIT_CRITICAL(&d.touch_mux);
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

esp_err_t usbx_display_init(void)
{
    d.empty = xQueueCreate(POOL, sizeof(uint8_t *));
    ESP_RETURN_ON_FALSE(d.empty, ESP_ERR_NO_MEM, TAG, "frame queue");
    for (int i = 0; i < POOL; i++) {
        uint8_t *f = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_CACHE_ALIGNED);
        ESP_RETURN_ON_FALSE(f, ESP_ERR_NO_MEM, TAG, "frame %d", i);
        xQueueSend(d.empty, &f, 0);
    }
    return ESP_OK;
}

void usbx_display_init_abort(void)
{
    uint8_t *frame;
    while (d.empty && xQueueReceive(d.empty, &frame, 0) == pdTRUE) {
        heap_caps_free(frame);
    }
    if (d.empty) vQueueDelete(d.empty);
    d.empty = NULL;
}

uint16_t *usbx_display_take(void)
{
    return atomic_exchange(&d.ready, NULL);
}

void usbx_display_release(uint16_t *frame)
{
    if (frame) {
        xQueueSend(d.empty, &frame, 0);
    }
}

void usbx_display_reset(void)
{
    if (d.cur) {
        usbx_display_release((uint16_t *)d.cur);
        d.cur = NULL;
    }
    usbx_display_release(usbx_display_take());
    d.hlen = 0;
    d.got = d.skip = 0;
    d.warned = false;
    d.started = d.mirror = false;
    d.fps = 0;
    d.win_frames = 0;
    d.win_t0 = d.log_t0 = esp_timer_get_time();
    atomic_store(&d.touch_kick, false);
    portENTER_CRITICAL(&d.touch_mux);
    memset(&d.hid_q, 0, sizeof(d.hid_q));
    memset(&d.ven_q, 0, sizeof(d.ven_q));
    portEXIT_CRITICAL(&d.touch_mux);
}

void usbx_display_state(usbx_state_t *out)
{
    out->display_streaming = g_usbx_desc_mode == USBX_DISPLAY && d.started;
    out->display_fps = out->display_streaming ? d.fps : 0;
}

/* ---- frames from the PC (USB task) --------------------------------------- */
static void frame_done(void)
{
    esp_cache_msync(d.cur, FRAME_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    uint16_t *f = (uint16_t *)d.cur;
    d.cur = NULL;
    d.started = true;
    d.win_frames++;
    d.log_frames++;
    portENTER_CRITICAL(&d.touch_mux);
    usbx_frame_sink_t sink = d.sink;
    void *ctx = d.sink_ctx;
    portEXIT_CRITICAL(&d.touch_mux);
    if (sink && sink(f, ctx)) {
        return;
    }
    uint16_t *unseen = atomic_exchange(&d.ready, f);
    if (unseen) {
        usbx_display_release(unseen);
        d.log_dropped++;
    }
}

static void on_header(void)
{
    const uint8_t *h = d.hdr;
    uint8_t type = h[2], cmd = h[3];
    uint32_t total = (uint32_t)(h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24) >> 10;
    d.skip = total;
    if (type == TYPE_END) {
        if (cmd == CMD_TOUCH) {
            d.mirror = true;
        } else if (cmd == CMD_QUIT) {
            d.started = false;
        }
        return;
    }
    if (type != TYPE_RGB565 || rd16(h + 4) || rd16(h + 6) || rd16(h + 8) != USBX_DISPLAY_W ||
        rd16(h + 10) != USBX_DISPLAY_H || total != FRAME_BYTES) {
        if (!d.warned) {
            d.warned = true;
            ESP_LOGW(TAG, "skipping frame type %u %ux%u+%u+%u, %lu B (want full-screen RGB565)", type,
                     rd16(h + 8), rd16(h + 10), rd16(h + 4), rd16(h + 6), (unsigned long)total);
        }
        return;
    }
    uint8_t *f = NULL;
    if (xQueueReceive(d.empty, &f, 0) != pdTRUE) {
        d.log_dropped++;
        return;
    }
    d.skip = 0;
    d.cur = f;
    d.got = 0;
}

void tud_vendor_rx_cb(uint8_t idx, const uint8_t *buf, uint16_t len)
{
    (void)idx;
    while (len) {
        uint32_t n;
        if (d.cur) {
            n = FRAME_BYTES - d.got;
            n = n < len ? n : len;
            memcpy(d.cur + d.got, buf, n);
            d.got += n;
            if (d.got == FRAME_BYTES) {
                frame_done();
            }
        } else if (d.skip) {
            n = d.skip < len ? d.skip : len;
            d.skip -= n;
        } else {
            n = HDR_LEN - d.hlen;
            n = n < len ? n : len;
            memcpy(d.hdr + d.hlen, buf, n);
            d.hlen += n;
            if (d.hlen == HDR_LEN) {
                d.hlen = 0;
                on_header();
            }
        }
        buf += n;
        len -= n;
    }
}

/* ---- touch to the PC ------------------------------------------------------- */
void usbx_display_touch(int x, int y, bool down)
{
    if (g_usbx_desc_mode != USBX_DISPLAY || !d.empty) {
        return;
    }
    usbx_touch_sample_t t = {
        .x = (int16_t)(x < 0 ? 0 : x >= USBX_DISPLAY_W ? USBX_DISPLAY_W - 1 : x),
        .y = (int16_t)(y < 0 ? 0 : y >= USBX_DISPLAY_H ? USBX_DISPLAY_H - 1 : y),
        .down = down,
    };
    portENTER_CRITICAL(&d.touch_mux);
    usbx_touch_queue_push(&d.hid_q, t);
    if (d.mirror)
        usbx_touch_queue_push(&d.ven_q, t);
    portEXIT_CRITICAL(&d.touch_mux);
    touch_nudge();
}

void usbx_display_right_button(bool down)
{
    if (g_usbx_desc_mode != USBX_DISPLAY || !d.empty || !d.mirror) {
        return;
    }
    usbx_touch_sample_t t = {.down = down, .right = true};
    portENTER_CRITICAL(&d.touch_mux);
    usbx_touch_queue_push(&d.ven_q, t);
    portEXIT_CRITICAL(&d.touch_mux);
    touch_nudge();
}

static void stats(void)
{
    int64_t now = esp_timer_get_time();
    if (!d.win_t0) {
        d.win_t0 = d.log_t0 = now;
        return;
    }
    if (now - d.win_t0 >= FPS_WINDOW_US) {
        d.fps = (uint16_t)((uint64_t)d.win_frames * 1000000 / (uint64_t)(now - d.win_t0));
        d.win_frames = 0;
        d.win_t0 = now;
    }
    if (now - d.log_t0 >= LOG_EVERY_US) {
        if (d.log_frames || d.log_dropped) {
            ESP_LOGI(TAG, "received %lu frames in %lld ms (%lu replaced or dropped)", (unsigned long)d.log_frames,
                     (now - d.log_t0) / 1000, (unsigned long)d.log_dropped);
        }
        d.log_frames = d.log_dropped = 0;
        d.log_t0 = now;
    }
}

static void service_touches(void)
{
    if (g_usbx_desc_mode != USBX_DISPLAY || !tud_mounted() || tud_suspended()) {
        return;
    }
    usbx_touch_sample_t t;
    /* Overflow cancellation includes a right-button release; HID has no
     * corresponding report, so discard that vendor-only safety sample. */
    while (tud_hid_ready() && touch_pop(&d.hid_q, &t)) {
        if (t.right) {
            continue;
        }
        /* Contact 0 only; a lift is reported once with the tip bit clear. */
        uint8_t r[USBX_TOUCH_POINTS * 10 + 1] = {0};
        r[0] = t.down ? 1 : 0;
        put16(r + 2, (uint16_t)t.x);
        put16(r + 4, (uint16_t)t.y);
        put16(r + 6, 8);
        put16(r + 8, 8);
        r[sizeof(r) - 1] = 1;
        tud_hid_report(USBX_RID_TOUCH, r, sizeof(r));
        break;
    }
    if (d.mirror && tud_vendor_n_write_available(0) >= 8U && touch_pop(&d.ven_q, &t)) {
        uint8_t p[8] = {t.right ? 'B' : 'T', t.down ? 1 : 0};
        put16(p + 2, (uint16_t)t.x);
        put16(p + 4, (uint16_t)t.y);
        tud_vendor_n_write(0, p, sizeof(p));
    }
}

/* The next pending edge need not wait for video traffic to become idle. */
void tud_vendor_tx_cb(uint8_t idx, uint32_t sent_bytes)
{
    (void)sent_bytes;
    if (!idx) service_touches();
}

void usbx_display_poll(void)
{
    stats();
    service_touches();
}

void tud_hid_report_complete_cb(uint8_t instance, const uint8_t *report, uint16_t len)
{
    (void)report;
    (void)len;
    if (!instance && g_usbx_desc_mode == USBX_DISPLAY) service_touches();
}
