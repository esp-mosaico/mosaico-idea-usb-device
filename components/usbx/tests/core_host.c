// SPDX-License-Identifier: Apache-2.0
// Exercise the production switch transaction with queue/PHY/endpoint spies.
#include "../usbx_core.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef USBX_HOST_REAL_IO
#include <stdatomic.h>
#include <sched.h>
static _Thread_local bool pause_hid_snapshot, native_isr;
static atomic_bool snapshot_paused, resume_snapshot;
static void wait_flag(atomic_bool *flag)
{
    for (unsigned i = 0; i < 1000000 && !atomic_load(flag); ++i) sched_yield();
    assert(atomic_load(flag));
}
static void hid_unlock(portMUX_TYPE *mux)
{
    pthread_mutex_unlock(mux);
    if (pause_hid_snapshot) {
        pause_hid_snapshot = false;
        atomic_store(&snapshot_paused, true);
        wait_flag(&resume_snapshot);
    }
}
#undef taskEXIT_CRITICAL
#define taskEXIT_CRITICAL(m) hid_unlock(m)
#define portENTER_CRITICAL_SAFE taskENTER_CRITICAL
#define portEXIT_CRITICAL_SAFE taskEXIT_CRITICAL
#define portENTER_CRITICAL taskENTER_CRITICAL
#define portEXIT_CRITICAL taskEXIT_CRITICAL
#define TAG hid_tag
#define usbx_hid_init native_hid_init
#define usbx_hid_init_abort native_hid_init_abort
#define usbx_hid_reset native_hid_reset
#define usbx_hid_bus_reset native_hid_bus_reset
#define usbx_hid_mount native_hid_mount
#define usbx_hid_poll native_hid_poll
void native_hid_bus_reset(void);
#ifndef USBX_HID_SOURCE
#define USBX_HID_SOURCE "../usbx_hid.c"
#endif
#include USBX_HID_SOURCE
#undef taskEXIT_CRITICAL
#define taskEXIT_CRITICAL(m) pthread_mutex_unlock(m)
#undef TAG
#undef usbx_hid_init
#undef usbx_hid_init_abort
#undef usbx_hid_reset
#undef usbx_hid_bus_reset
#undef usbx_hid_mount
#undef usbx_hid_poll
#define TAG display_tag
#define usbx_display_init native_display_init
#define usbx_display_init_abort native_display_init_abort
#define usbx_display_reset native_display_reset
#define usbx_display_poll native_display_poll
#define usbx_display_state native_display_state
#include "../usbx_display.c"
#undef TAG
#undef usbx_display_init
#undef usbx_display_init_abort
#undef usbx_display_reset
#undef usbx_display_poll
#undef usbx_display_state
typedef struct { unsigned count, length; size_t size; uint8_t *items; } host_queue_t;
static unsigned hid_reports, video_submissions, remote_wakeups;
static bool suspended, mounted, hid_ready;
static uint8_t last_report[8], last_id;
static bool host_held[USBX_RID_CONSUMER + 1];
#endif
static int checks, prepares, returned, connects, disconnects;
static int64_t test_time;
static bool connected;
static usbx_mode_t queued;
static int fail_setup, setup_calls, live_setup;
static bool queue_full, fail_phy_release;
static unsigned pending_requests;
#define CHECK(x)                                                                                               \
    do {                                                                                                       \
        checks++;                                                                                              \
        if (!(x)) {                                                                                            \
            fprintf(stderr, "FAIL %d %s\n", __LINE__, #x);                                                     \
            assert(x);                                                                                         \
        }                                                                                                      \
    } while (0)
int64_t esp_timer_get_time(void)
{
    return test_time;
}
void tud_task_ext(uint32_t ms, bool isr)
{
    (void)isr;
    test_time += (int64_t)ms * 1000;
}
bool tud_connected(void)
{
    return connected;
}
tusb_speed_t tud_speed_get(void) { return TUSB_SPEED_HIGH; }
bool tud_suspended(void)
{
#ifdef USBX_HOST_REAL_IO
    return suspended;
#else
    return false;
#endif
}
bool tud_connect(void)
{
    connected = true;
    connects++;
    return true;
}
bool tud_disconnect(void)
{
    connected = false;
    disconnects++;
    return true;
}
bool tud_rhport_init(uint8_t r, const tusb_rhport_init_t *p)
{
    (void)r;
    (void)p;
    return true;
}
bool tud_configure(uint8_t r, uint32_t id, const void *p)
{
    (void)r;
    (void)id;
    (void)p;
    return true;
}
esp_err_t usb_new_phy(const usb_phy_config_t *c, usb_phy_handle_t *p)
{
    (void)c;
    CHECK(usbx_init() == ESP_ERR_INVALID_STATE && "concurrent init must not allocate another port");
    CHECK(usbx_switch(USBX_AUDIO) == ESP_ERR_INVALID_STATE);
    setup_calls++;
    if (fail_setup == 1) return ESP_FAIL;
    *p = (void *)1;
    live_setup |= 1 << 1;
    return ESP_OK;
}
esp_err_t usb_del_phy(usb_phy_handle_t p)
{
    CHECK(p == (void *)1);
    if (fail_phy_release) return ESP_FAIL;
    live_setup &= ~(1 << 1);
    return ESP_OK;
}
QueueHandle_t xQueueCreate(unsigned n, size_t z)
{
#ifdef USBX_HOST_REAL_IO
    if (n != 4) {
        host_queue_t *q = calloc(1, sizeof(*q));
        CHECK(q);
        *q = (host_queue_t){.length = n, .size = z, .items = calloc(n, z)};
        CHECK(q->items);
        return q;
    }
#endif
    (void)n;
    (void)z;
    if (fail_setup == 2) return NULL;
    live_setup |= 1 << 2;
    return (void *)1;
}
void vQueueDelete(QueueHandle_t q)
{
#ifdef USBX_HOST_REAL_IO
    if (q != (void *)1) {
        CHECK(!native_isr && "queue API must stay outside the reset IRQ hook");
        host_queue_t *queue = q;
        free(queue->items);
        free(queue);
        return;
    }
#endif
    CHECK(q == (void *)1);
    live_setup &= ~(1 << 2);
}
int xQueueSend(QueueHandle_t q, const void *p, unsigned t)
{
#ifdef USBX_HOST_REAL_IO
    if (q != (void *)1) {
        CHECK(!native_isr && "queue API must stay outside the reset IRQ hook");
        host_queue_t *queue = q;
        if (queue->count == queue->length) return 0;
        memcpy(queue->items + queue->count++ * queue->size, p, queue->size);
        return pdTRUE;
    }
#endif
    (void)q;
    (void)t;
    int locked = pthread_mutex_trylock(&s.request_mux);
    if (!locked) pthread_mutex_unlock(&s.request_mux);
    CHECK(locked != 0 && "publish under request lock");
    if (queue_full) return 0;
    memcpy(&queued, p, sizeof queued);
    return pdTRUE;
}
int xQueueReceive(QueueHandle_t q, void *p, unsigned t)
{
#ifdef USBX_HOST_REAL_IO
    if (q != (void *)1) {
        CHECK(!native_isr && "queue API must stay outside the reset IRQ hook");
        host_queue_t *queue = q;
        if (!queue->count) return 0;
        memcpy(p, queue->items, queue->size);
        --queue->count;
        memmove(queue->items, queue->items + queue->size, queue->count * queue->size);
        return pdTRUE;
    }
#endif
    (void)q;
    (void)p;
    (void)t;
    return 0;
}
#ifdef USBX_HOST_REAL_IO
int xQueueReset(QueueHandle_t q)
{
    CHECK(!native_isr && "queue reset must stay outside the reset IRQ hook");
    ((host_queue_t *)q)->count = 0;
    return pdTRUE;
}
bool tud_mounted(void) { return mounted; }
bool tud_remote_wakeup(void) { ++remote_wakeups; return true; }
bool tud_hid_n_ready(uint8_t instance) { (void)instance; return hid_ready; }
bool tud_hid_n_report(uint8_t instance, uint8_t id, const void *report, uint16_t len)
{
    (void)instance;
    CHECK(len <= sizeof(last_report));
    memset(last_report, 0, sizeof(last_report));
    memcpy(last_report, report, len);
    last_id = id;
    if (id >= USBX_RID_KEYBOARD && id <= USBX_RID_CONSUMER) {
        const uint8_t *bytes = report;
        bool held = false;
        unsigned state_bytes = id == USBX_RID_MOUSE ? 1 : len;
        for (unsigned i = 0; i < state_bytes; ++i) held |= bytes[i] != 0;
        host_held[id] = held;
    }
    ++hid_reports;
    return true;
}
bool tud_hid_n_mouse_report(uint8_t instance, uint8_t id, uint8_t buttons, int8_t x, int8_t y,
                            int8_t wheel, int8_t pan)
{
    hid_mouse_report_t report = {.buttons = buttons, .x = x, .y = y, .wheel = wheel, .pan = pan};
    return tud_hid_n_report(instance, id, &report, sizeof(report));
}
uint32_t tud_vendor_n_write_available(uint8_t instance) { (void)instance; return 0; }
uint32_t tud_vendor_n_write(uint8_t instance, const void *buffer, uint32_t n)
{ (void)instance; (void)buffer; return n; }
void usbd_defer_func(osal_task_func_t fn, void *param, bool isr)
{ (void)fn; (void)param; CHECK(!isr); }
#endif
unsigned uxQueueMessagesWaiting(QueueHandle_t q)
{
#ifdef USBX_HOST_REAL_IO
    if (q && q != (void *)1) {
        return ((host_queue_t *)q)->count;
    }
#endif
    (void)q;
    return pending_requests;
}
void vTaskDelete(TaskHandle_t h)
{
    (void)h;
}
int xPortGetCoreID(void) { return 0; }
int xTaskCreatePinnedToCore(void (*f)(void *), const char *n, unsigned z, void *p, unsigned pr, TaskHandle_t *h,
                            int core)
{
    (void)f;
    (void)n;
    (void)z;
    (void)p;
    (void)pr;
    CHECK(core == 0);
    if (fail_setup == 7) return 0;
    *h = (void *)1;
    return pdPASS;
}
int esp_read_mac(uint8_t *p, int type)
{
    (void)type;
    memcpy(p, "123456", 6);
    return 0;
}
const char *usbx_net_mac_string(void)
{
    return "313233343536";
}
void usbd_edpt_stall(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
}
void usbd_edpt_clear_stall(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
}
bool usbd_edpt_release(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
    return true;
}
bool tud_video_n_streaming(uint_fast8_t c, uint_fast8_t st)
{
    (void)c;
    (void)st;
    return true;
}
bool tud_video_n_frame_xfer(uint_fast8_t c, uint_fast8_t st, void *p, size_t n)
{
    (void)c;
    (void)st;
    (void)n;
    CHECK(!p);
#ifdef USBX_HOST_REAL_IO
    ++video_submissions;
#endif
    return true;
}
esp_err_t usbx_audio_init(void)
{
    live_setup |= 1 << 4;
    return fail_setup == 4 ? ESP_ERR_NO_MEM : ESP_OK;
}
void usbx_audio_init_abort(void) { live_setup &= ~(1 << 4); }
void usbx_audio_enable(bool on)
{
    (void)on;
}
void usbx_audio_bus_reset(void)
{
}
void usbx_audio_suspend(bool paused) { (void)paused; }
void usbx_audio_poll(void)
{
}
void usbx_audio_state(usbx_state_t *p)
{
    (void)p;
}
void usbx_audio_local_mute(bool a, bool b)
{
    (void)a;
    (void)b;
}
esp_err_t usbx_hid_init(void)
{
    live_setup |= 1 << 3;
#ifdef USBX_HOST_REAL_IO
    return fail_setup == 3 ? ESP_ERR_NO_MEM : native_hid_init();
#else
    return fail_setup == 3 ? ESP_ERR_NO_MEM : ESP_OK;
#endif
}
void usbx_hid_init_abort(void)
{
#ifdef USBX_HOST_REAL_IO
    native_hid_init_abort();
#endif
    live_setup &= ~(1 << 3);
}
void usbx_hid_reset(void)
{
#ifdef USBX_HOST_REAL_IO
    native_hid_reset();
#endif
}
void usbx_hid_bus_reset(void)
{
#ifdef USBX_HOST_REAL_IO
    native_hid_bus_reset();
#endif
}
void usbx_hid_mount(void)
{
#ifdef USBX_HOST_REAL_IO
    native_hid_mount();
#endif
}
void usbx_hid_poll(void)
{
#ifdef USBX_HOST_REAL_IO
    native_hid_poll();
#endif
}
esp_err_t usbx_display_init(void)
{
    live_setup |= 1 << 5;
#ifdef USBX_HOST_REAL_IO
    return fail_setup == 5 ? ESP_ERR_NO_MEM : native_display_init();
#else
    return fail_setup == 5 ? ESP_ERR_NO_MEM : ESP_OK;
#endif
}
void usbx_display_init_abort(void)
{
#ifdef USBX_HOST_REAL_IO
    native_display_init_abort();
#endif
    live_setup &= ~(1 << 5);
}
void usbx_display_reset(void)
{
#ifdef USBX_HOST_REAL_IO
    native_display_reset();
#endif
}
void usbx_display_poll(void)
{
}
void usbx_display_state(usbx_state_t *p)
{
#ifdef USBX_HOST_REAL_IO
    native_display_state(p);
#endif
    (void)p;
}
esp_err_t usbx_net_init(void)
{
    live_setup |= 1 << 6;
    return fail_setup == 6 ? ESP_ERR_NO_MEM : ESP_OK;
}
void usbx_net_init_abort(void) { live_setup &= ~(1 << 6); }
void usbx_net_reset(void)
{
}
void usbx_net_poll(void)
{
}
void usbx_net_state(usbx_state_t *p, bool m)
{
    (void)p;
    (void)m;
}
void usbx_storage_start(void) {}
void usbx_storage_stop(void) {}
void usbx_storage_bus_reset(void) {}
void usbx_storage_state(usbx_state_t *p) { (void)p; }
static void done(int cam, uint8_t *p, void *ctx)
{
    (void)p;
    (void)ctx;
    CHECK(cam == 0);
    returned++;
}
static esp_err_t prepare(void *ctx, usbx_camera_caps_t *out)
{
    (void)ctx;
    CHECK(!connected);
    CHECK(returned == prepares);
    prepares++;
    *out = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_OV3640, 2048, 1536, 666666, 1024 * 1024};
    return ESP_OK;
}
#ifdef USBX_HOST_REAL_IO
static void suspend_camera_io(void)
{
    /* COMMIT and a partially transferred frame survive host sleep. */
    unsigned loans = (unsigned)returned;
    usbx_camera_request_t before, after;
    CHECK(usbx_camera_get_request(0, &before) && before.committed);
    suspended = true;
    tud_suspend_cb(false);
    CHECK(usbx_camera_get_request(0, &after) && after.committed &&
          after.generation == before.generation && "suspend must preserve UVC COMMIT");
    CHECK((unsigned)returned == loans && "suspend must retain in-flight UVC frame");
    test_time += 5000000;
    CHECK(usbx_camera_streaming(0) && "sleep must not trigger the capture owner's stale-host withdrawal");
    uint8_t payload[100];
    tud_video_payload_request_t packet = {payload, sizeof(payload), 0};
    tud_video_prepare_payload_cb(1, 0, &packet);
    tud_video_frame_xfer_complete_cb(1, 0);
    test_time += before.interval_100ns / 10;
    unsigned submits = video_submissions;
    usbx_video_poll();
    CHECK(video_submissions == submits && "suspended UVC must not submit new frames");
    suspended = false;
    tud_resume_cb();
    CHECK(usbx_camera_get_request(0, &after) && after.committed && after.commit_id == before.commit_id);
    CHECK(usbx_camera_streaming(0) && "resumed host activity age must exclude sleep time");
    test_time += before.interval_100ns / 10;
    usbx_video_poll();
    CHECK(video_submissions == submits + 1 && "UVC must resume without a new COMMIT");
    test_time += 1000001;
    CHECK(!usbx_camera_streaming(0));
    suspended = true; tud_suspend_cb(false); test_time += 5000000;
    CHECK(!usbx_camera_streaming(0) && "suspend must not revive a previously stale host");
    suspended = false; tud_resume_cb();
    CHECK(!usbx_camera_streaming(0) && "resume must not renew a previously stale host");
}
static void display_suspend_io(void)
{
    g_usbx_desc_mode = USBX_DISPLAY;
    mounted = true;
    tud_mount_cb();
    uint8_t hdr[16] = {0};
    hdr[8] = USBX_DISPLAY_W & 255; hdr[9] = USBX_DISPLAY_W >> 8;
    hdr[10] = USBX_DISPLAY_H & 255; hdr[11] = USBX_DISPLAY_H >> 8;
    uint32_t size = FRAME_BYTES << 10;
    memcpy(hdr + 12, &size, sizeof(size));
    uint8_t data[251]; memset(data, 0x6b, sizeof(data));
    tud_vendor_rx_cb(0, hdr, 9);
    suspended = true; tud_suspend_cb(false); suspended = false; tud_resume_cb();
    tud_vendor_rx_cb(0, hdr + 9, sizeof(hdr) - 9);
    tud_vendor_rx_cb(0, data, sizeof(data));
    CHECK(d.cur && d.got == sizeof(data) && "suspend must preserve partial DISPLAY header");
    uint8_t *frame = d.cur;
    suspended = true; tud_suspend_cb(false); suspended = false; tud_resume_cb();
    CHECK(d.cur == frame && d.got == sizeof(data) && "suspend must preserve partial DISPLAY payload");
    for (size_t at = sizeof(data); at < FRAME_BYTES;) {
        size_t n = FRAME_BYTES - at;
        if (n > sizeof(data)) n = sizeof(data);
        tud_vendor_rx_cb(0, data, (uint16_t)n); at += n;
    }
    uint16_t *shown = usbx_display_take();
    CHECK(shown && !d.cur && !d.hlen && !d.skip);
    bool valid = true;
    for (size_t i = 0; i < FRAME_BYTES; ++i) valid &= ((uint8_t *)shown)[i] == 0x6b;
    CHECK(valid && "resumed DISPLAY frame must retain every payload byte");
    usbx_display_release(shown);

    tud_vendor_rx_cb(0, hdr, sizeof(hdr));
    tud_vendor_rx_cb(0, data, sizeof(data));
    CHECK(d.cur && d.got == sizeof(data));
    update_link();
    CHECK(s.link == USBX_LINKED);
    mounted = false;
    native_isr = true;
    tud_event_hook_cb(BOARD_TUD_RHPORT, DCD_EVENT_BUS_RESET, true);
    native_isr = false;
    update_link();
    CHECK(s.link == USBX_LINKING && "bus reset starts a fresh enumeration");
    /* TinyUSB calls mount again without calling unmount on a bus reset. */
    mounted = true;
    tud_mount_cb();
    tud_vendor_rx_cb(0, hdr, sizeof(hdr));
    memset(data, 0xa5, sizeof(data));
    for (size_t at = 0; at < FRAME_BYTES;) {
        size_t n = FRAME_BYTES - at;
        if (n > sizeof(data)) n = sizeof(data);
        tud_vendor_rx_cb(0, data, (uint16_t)n); at += n;
    }
    shown = usbx_display_take();
    CHECK(shown && "new DISPLAY session must decode its first frame");
    valid = true;
    for (size_t i = 0; i < FRAME_BYTES; ++i) valid &= ((uint8_t *)shown)[i] == 0xa5;
    CHECK(valid && "new DISPLAY session must receive every byte of its first frame");
    usbx_display_release(shown);
    usbx_display_reset();
}
static void *old_hid_producer(void *arg)
{
    (void)arg; pause_hid_snapshot = true;
    usbx_hid_key(USBX_KEY_COPY, false, true);
    return NULL;
}
static void hid_lifecycle_io(bool reset_only)
{
    g_usbx_desc_mode = USBX_INPUT; mounted = true; hid_ready = false; tud_mount_cb();
    if (!reset_only) {
    usbx_hid_key(USBX_KEY_COPY, false, true);
    usbx_hid_mouse(400, -300, 2, 1);
    mounted = false; tud_umount_cb();
    usbx_hid_key(USBX_KEY_PASTE, false, true);
    usbx_hid_mouse(100, 100, 1, 1);
    mounted = true; tud_mount_cb(); hid_ready = true;
    for (unsigned i = 0; i < 12; ++i) usbx_hid_poll();
    CHECK(!hid_reports && "unmount/offline reports must not replay after re-enumeration");
    }
    hid_ready = false;
    usbx_hid_key(USBX_KEY_COPY, false, true); usbx_hid_mouse(300, 100, 1, 1);
    native_isr = true; tud_event_hook_cb(BOARD_TUD_RHPORT, DCD_EVENT_BUS_RESET, true); native_isr = false;
    usbx_hid_key(USBX_KEY_PASTE, false, true); usbx_hid_mouse(100, 100, 1, 1);
    tud_mount_cb(); hid_ready = true;
    for (unsigned i = 0; i < 12; ++i) usbx_hid_poll();
    CHECK(!hid_reports && "bus reset must invalidate queued reports and racing producers");
    pthread_t producer;
    atomic_store(&snapshot_paused, false); atomic_store(&resume_snapshot, false);
    CHECK(!pthread_create(&producer, NULL, old_hid_producer, NULL)); wait_flag(&snapshot_paused);
    native_isr = true; tud_event_hook_cb(BOARD_TUD_RHPORT, DCD_EVENT_BUS_RESET, true); native_isr = false;
    tud_mount_cb();
    atomic_store(&resume_snapshot, true); CHECK(!pthread_join(producer, NULL));
    usbx_hid_poll();
    CHECK(!hid_reports && "key snapshot from an older mount must not enter the new queue");
    usbx_hid_key(USBX_KEY_ENTER, false, true); usbx_hid_poll();
    CHECK(hid_reports == 1 && last_id == USBX_RID_KEYBOARD && last_report[2] == HID_KEY_ENTER);
    usbx_hid_key(USBX_KEY_ENTER, false, false); usbx_hid_poll();
    CHECK(hid_reports == 2 && last_report[2] == 0);
    unsigned wakeups = remote_wakeups;
    suspended = true;
    usbx_hid_poll();
    CHECK(remote_wakeups == wakeups && "idle suspend must not trigger remote wakeup");
    usbx_hid_key(USBX_KEY_ENTER, false, true);
    usbx_hid_poll();
    CHECK(remote_wakeups == wakeups + 1 && "pending HID input triggers remote wakeup");
    suspended = false;
    usbx_hid_reset();
    g_usbx_desc_mode = USBX_AUDIO;
}

static void queue_mouse_edges(void)
{
    for (unsigned i = 0; i < QUEUE_LEN; ++i)
        usbx_hid_mouse(0, 0, 0, (i % 2 == 0) ? 2 : 1);
}

static void hid_backpressure_io(void)
{
    g_usbx_desc_mode = USBX_INPUT; mounted = hid_ready = true; tud_mount_cb();
    usbx_hid_key(USBX_KEY_COPY, false, true); usbx_hid_poll();
    usbx_hid_key(USBX_KEY_PLAY, false, true); usbx_hid_poll();
    usbx_hid_mouse(0, 0, 0, 1); usbx_hid_poll();
    CHECK(host_held[USBX_RID_KEYBOARD] && host_held[USBX_RID_CONSUMER] && host_held[USBX_RID_MOUSE]);

    usbx_hid_mouse(200, -200, 0, 1);
    usbx_hid_mouse(0, 0, 0, 0);
    usbx_hid_poll();
    CHECK(last_id == USBX_RID_MOUSE && last_report[0] == 1 && (int8_t)last_report[1] == 127);
    usbx_hid_poll();
    CHECK(last_report[0] == 1 && (int8_t)last_report[1] == 73 && (int8_t)last_report[2] == -73 &&
          "complete the drag with the original buttons before releasing");
    usbx_hid_poll();
    CHECK(last_report[0] == 0);
    usbx_hid_mouse(0, 0, 0, 1); usbx_hid_poll();

    hid_ready = false;
    queue_mouse_edges();
    usbx_hid_key(USBX_KEY_COPY, false, false);
    usbx_hid_key(USBX_KEY_ENTER, false, true);
    usbx_hid_key(USBX_KEY_PLAY, false, false);
    usbx_hid_mouse(0, 0, 0, 0);
    unsigned before = hid_reports;
    usbx_hid_poll();
    CHECK(hid_reports == before);

    hid_ready = true;
    usbx_hid_poll();
    CHECK(last_id == USBX_RID_MOUSE && last_report[0] == 2 && "queued button edges retain FIFO order");
    // The release must replace the pending press even with space in the FIFO.
    usbx_hid_key(USBX_KEY_ENTER, false, false);
    for (unsigned i = 1; i < QUEUE_LEN + 3; ++i) usbx_hid_poll();
    CHECK(!host_held[USBX_RID_CONSUMER] && "full HID queue must deliver the consumer release");
    CHECK(!host_held[USBX_RID_MOUSE] && "full HID queue must deliver the mouse release");
    CHECK(!host_held[USBX_RID_KEYBOARD] && "pending keyboard press must not overtake its release");
    CHECK(hid_reports == before + QUEUE_LEN + 3 && "overflow sends one current report per affected type");

    usbx_hid_mouse(0, 0, 0, 1);
    queue_mouse_edges();
    usbx_hid_key(USBX_KEY_ENTER, false, true);
    native_isr = true; tud_event_hook_cb(BOARD_TUD_RHPORT, DCD_EVENT_BUS_RESET, true); native_isr = false;
    tud_mount_cb();
    before = hid_reports;
    for (unsigned i = 0; i < QUEUE_LEN + 3; ++i) usbx_hid_poll();
    CHECK(hid_reports == before && "bus reset discards pending overflow state");
    usbx_hid_reset();
    g_usbx_desc_mode = USBX_AUDIO;
}
#endif
int main(void)
{
    usbx_get_state(NULL);
    CHECK(usbx_camera_refresh() == ESP_ERR_INVALID_STATE);
    CHECK(usbx_switch(USBX_AUDIO) == ESP_ERR_INVALID_STATE);
    for (fail_setup = 1; fail_setup <= 7; ++fail_setup) {
        CHECK(usbx_init() != ESP_OK);
        CHECK(!s.task && !s.req && !s.phy && !s.initializing && !live_setup);
    }
    fail_setup = 0;
    CHECK(usbx_init() == ESP_OK);
#ifdef USBX_HOST_REAL_IO
    if (getenv("USBX_HOST_CASE")) {
        if (!strcmp(getenv("USBX_HOST_CASE"), "hid")) hid_lifecycle_io(false);
        else if (!strcmp(getenv("USBX_HOST_CASE"), "hid-reset")) hid_lifecycle_io(true);
        else if (!strcmp(getenv("USBX_HOST_CASE"), "hid-backpressure")) hid_backpressure_io();
        else if (!strcmp(getenv("USBX_HOST_CASE"), "display")) display_suspend_io();
        else CHECK(false && "unknown lifecycle test case");
        usbx_hid_init_abort(); usbx_display_init_abort();
        printf("PASS %d production %s lifecycle checks\n", checks, getenv("USBX_HOST_CASE"));
        return 0;
    }
#endif
    int starts = setup_calls;
    CHECK(usbx_init() == ESP_OK && setup_calls == starts);
    queue_full = true;
    CHECK(usbx_switch(USBX_AUDIO) == ESP_ERR_TIMEOUT);
    CHECK(s.mode == USBX_NONE && s.link == USBX_OFF);
    queue_full = false;
    usbx_camera_set_done(done, NULL);
    usbx_camera_set_prepare(prepare, NULL);
    CHECK(usbx_switch(USBX_CAMERA) == ESP_OK && queued == USBX_CAMERA);
    queue_full = true;
    CHECK(usbx_switch(USBX_NONE) == ESP_ERR_TIMEOUT && s.mode == USBX_CAMERA && queued == USBX_CAMERA);
    CHECK(usbx_camera_refresh() == ESP_ERR_TIMEOUT && s.mode == USBX_CAMERA);
    queue_full = false;
    do_switch(queued, false);
    CHECK(prepares == 1 && connects == 1 && !returned);
    video_probe_and_commit_control_t pc = {
        .bFormatIndex = 1, .bFrameIndex = 1, .dwFrameInterval = 666666, .dwMaxPayloadTransferSize = 2048};
    CHECK(tud_video_commit_cb(1, 0, &pc) == VIDEO_ERROR_NONE);
    usbx_camera_request_t r;
    CHECK(usbx_camera_get_request(0, &r));
    uint8_t loan[100] = {0};
    CHECK(usbx_camera_offer_frame(0, loan, sizeof loan, sizeof loan, r.generation));
    usbx_video_poll();
#ifdef USBX_HOST_REAL_IO
    suspend_camera_io();
#endif
    do_switch(USBX_CAMERA, false);
    CHECK(prepares == 1 && !returned);
    CHECK(usbx_camera_refresh() == ESP_OK && queued == CAMERA_REFRESH_REQUEST);
    do_switch(USBX_CAMERA, true);
    CHECK(prepares == 2 && returned == 1 && connects == 2 && disconnects >= 2);
    CHECK(usbx_switch(USBX_AUDIO) == ESP_OK);
    CHECK(usbx_camera_refresh() == ESP_ERR_INVALID_STATE);
    do_switch(USBX_AUDIO, false);
    CHECK(prepares == 2 && g_usbx_desc_mode == USBX_AUDIO);
#ifdef USBX_HOST_REAL_IO
    display_suspend_io();
    hid_lifecycle_io(false);
    hid_backpressure_io();
    usbx_hid_init_abort();
    usbx_display_init_abort();
#endif
    /* Model a fresh boot with a PHY release failure during setup. No new PHY
     * may be allocated over the retained handle on a later init call. */
    s.task = NULL;
    s.req = NULL;
    s.phy = NULL;
    live_setup = 0;
    fail_setup = 2;
    fail_phy_release = true;
    CHECK(usbx_init() == ESP_FAIL);
    CHECK(s.phy && !s.task && !s.req && live_setup == (1 << 1));
    starts = setup_calls;
    CHECK(usbx_init() == ESP_ERR_INVALID_STATE && setup_calls == starts);
    CHECK(usbx_switch(USBX_AUDIO) == ESP_ERR_INVALID_STATE);
    printf("PASS %d production init/queue/lifecycle/detach/prepare/refresh checks\n", checks);
    return 0;
}
