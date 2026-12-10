// SPDX-License-Identifier: Apache-2.0
// USB core: one owner task for the OTG HS port. Mode transitions rebuild
// TinyUSB only after external submitters and old producers are quiescent.
// PORT_USB_FULL_REINIT=0 retains the previous disconnect-only transaction.
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usbx_priv.h"
#include "device/usbd_pvt.h"
#include "device/dcd.h"

#if PORT_USB_FULL_REINIT && CFG_TUD_TASK_EVENTS_PER_RUN == 0
#error Full USB rebuild requires a bounded TinyUSB event budget
#endif

static const char *TAG = "usbx";

#define DETACH_HOLD_MS 300
#define LINK_TIMEOUT_MS 2500
#define TASK_STACK 6144
#define TASK_PRIO 7
#define TASK_CORE 0
#define CAMERA_REFRESH_REQUEST ((usbx_mode_t)(USBX__COUNT + 1))

static struct {
    usb_phy_handle_t phy;
    QueueHandle_t req;
    TaskHandle_t task;
    portMUX_TYPE request_mux;
    bool initializing;
    volatile usbx_mode_t mode; /* function the UI asked for */
    volatile usbx_link_t link;
    volatile bool mounted;
    int64_t link_t0;
#if PORT_USB_FULL_REINIT
    portMUX_TYPE defer_mux;
    bool defer_accepting;
    struct { void (*function)(void *); void *argument; } deferred[4];
    unsigned deferred_count;
    bool stack_ready;
#endif
} s = {.mode = USBX_NONE, .link = USBX_OFF, .request_mux = portMUX_INITIALIZER_UNLOCKED
#if PORT_USB_FULL_REINIT
       , .defer_mux = portMUX_INITIALIZER_UNLOCKED
#endif
};

bool usbx_supported(usbx_mode_t mode)
{
    return mode >= USBX_DISPLAY && mode < USBX__COUNT;
}

static bool has_audio(usbx_mode_t mode)
{
    return mode == USBX_AUDIO || mode == USBX_DISPLAY;
}

static esp_err_t phy_init(void)
{
    usb_phy_config_t conf = {
        .controller = USB_PHY_CTRL_OTG,
        .otg_mode = USB_OTG_MODE_DEVICE,
        .target = USB_PHY_TARGET_UTMI,
        .otg_speed = USB_PHY_SPEED_HIGH,
    };
    return usb_new_phy(&conf, &s.phy);
}

#if !PORT_USB_FULL_REINIT
static void pump(uint32_t ms)
{
    int64_t end = esp_timer_get_time() + (int64_t)ms * 1000;
    while (esp_timer_get_time() < end) {
        tud_task_ext(10, false);
    }
}

#endif

#include "usbx_lifecycle.inc"

static void do_switch(usbx_mode_t to, bool force)
{
#if PORT_USB_FULL_REINIT
    do_switch_full(to, force);
#else
    usbx_mode_t from = g_usbx_desc_mode;
    if (!force && to == from && to != USBX_STORAGE && (to == USBX_NONE || tud_connected())) {
        return;
    }
    ESP_LOGI(TAG, "switch %d -> %d", from, to);
    if (has_audio(from)) {
        usbx_audio_enable(false);
    }
    usbx_hid_reset();
    usbx_display_reset();
    usbx_video_reset();
    usbx_storage_stop();
    taskENTER_CRITICAL(&s.request_mux);
    s.link = to == USBX_NONE ? USBX_OFF : USBX_LINKING;
    s.mounted = false;
    taskEXIT_CRITICAL(&s.request_mux);
    tud_disconnect();
    pump(DETACH_HOLD_MS);
    g_usbx_desc_mode = to;
    usbx_net_reset();
    if (to == USBX_NONE) {
        return;
    }
    if (to == USBX_CAMERA)
        usbx_video_prepare();
    if (to == USBX_STORAGE)
        usbx_storage_start();
    if (has_audio(to)) {
        usbx_audio_enable(true);
    }
    taskENTER_CRITICAL(&s.request_mux);
    s.link_t0 = esp_timer_get_time();
    taskEXIT_CRITICAL(&s.request_mux);
    tud_connect();
#endif
}

static void update_link(void)
{
    taskENTER_CRITICAL(&s.request_mux);
    if (g_usbx_desc_mode == USBX_NONE) {
        s.link = USBX_OFF;
        taskEXIT_CRITICAL(&s.request_mux);
        return;
    }
    if (s.mounted && !tud_suspended()) {
        s.link = USBX_LINKED;
    } else if (s.link == USBX_LINKING && esp_timer_get_time() - s.link_t0 < LINK_TIMEOUT_MS * 1000LL) {
        /* still enumerating */
    } else {
        s.link = USBX_NOHOST;
    }
    taskEXIT_CRITICAL(&s.request_mux);
}

static void usb_task(void *arg)
{
    ESP_LOGI(TAG, "USB transport core %d", xPortGetCoreID());
#if PORT_USB_FULL_REINIT
    s.task = xTaskGetCurrentTaskHandle();
    if (!stack_start()) ESP_LOGE(TAG, "USB starts offline; awaiting explicit mode request");
#else
    /* In slave mode a bulk IN endpoint whose FIFO holds one packet idles until
     * the FIFO-empty interrupt refills it; with two, the next packet is
     * already there. Endpoint 2 IN is bulk only in NETWORK (and CAM 1). */
    tud_configure_param_t cfg = {.dwc2 = CFG_TUD_CONFIGURE_DWC2_DEFAULT};
    cfg.dwc2.bm_double_buffered = 1u << tu_edpt_number(USBX_NET_EP_IN);
    tud_configure(BOARD_TUD_RHPORT, TUD_CFGID_DWC2, &cfg);
    /* The OTG interrupt is allocated on the core that calls tusb_init. */
    if (!tusb_init()) {
        ESP_LOGE(TAG, "TinyUSB init failed");
        vTaskDelete(NULL);
        return;
    }
    tud_disconnect();
#endif
    for (;;) {
#if PORT_USB_FULL_REINIT
        if (s.stack_ready) tud_task_ext(5, false);
        else vTaskDelay(pdMS_TO_TICKS(10));
#else
        tud_task_ext(5, false);
#endif
        for (;;) {
            usbx_mode_t want = USBX_NONE;
            /* Admission and requested-mode publication use this same lock:
             * the worker cannot observe half of a successful submission. */
            taskENTER_CRITICAL(&s.request_mux);
            bool pending = xQueueReceive(s.req, &want, 0) == pdTRUE;
            usbx_mode_t next;
            while (pending && xQueueReceive(s.req, &next, 0) == pdTRUE) {
                want = next;
            }
            bool refresh = want == CAMERA_REFRESH_REQUEST;
            bool camera_selected = s.mode == USBX_CAMERA;
            taskEXIT_CRITICAL(&s.request_mux);
            if (!pending) break;
            if (!refresh || camera_selected)
                do_switch(refresh ? USBX_CAMERA : want, refresh);
        }
#if PORT_USB_FULL_REINIT
        if (!s.stack_ready) {
            update_link();
            continue;
        }
#endif
#if PORT_USB_FULL_REINIT
        poll_deferred();
#endif
        usbx_hid_poll();
        usbx_display_poll();
        usbx_audio_poll();
        usbx_video_poll();
        usbx_net_poll();
        update_link();
    }
}

esp_err_t usbx_init(void)
{
    taskENTER_CRITICAL(&s.request_mux);
    if (s.initializing) {
        taskEXIT_CRITICAL(&s.request_mux);
        return ESP_ERR_INVALID_STATE;
    }
    if (s.task) {
        taskEXIT_CRITICAL(&s.request_mux);
        return ESP_OK;
    }
    if (s.phy) {
        /* A previous PHY release failed. Keep its ownership rather than
         * allocating a second controller handle over an uncertain backend. */
        taskEXIT_CRITICAL(&s.request_mux);
        return ESP_ERR_INVALID_STATE;
    }
    s.initializing = true;
    taskEXIT_CRITICAL(&s.request_mux);

    usbx_desc_init();
    esp_err_t err = phy_init();
    if (err != ESP_OK) goto failed;
    s.req = xQueueCreate(4, sizeof(usbx_mode_t));
    if (!s.req) {
        err = ESP_ERR_NO_MEM;
        goto failed;
    }
    if ((err = usbx_hid_init()) != ESP_OK || (err = usbx_audio_init()) != ESP_OK ||
        (err = usbx_display_init()) != ESP_OK || (err = usbx_net_init()) != ESP_OK) goto failed;
    if (xTaskCreatePinnedToCore(usb_task, "usbx", TASK_STACK, NULL, TASK_PRIO, &s.task, TASK_CORE) != pdPASS) {
        err = ESP_ERR_NO_MEM;
        goto failed;
    }
    taskENTER_CRITICAL(&s.request_mux);
    s.initializing = false;
    taskEXIT_CRITICAL(&s.request_mux);
    ESP_LOGI(TAG, "USB core ready (OTG HS)");
    return ESP_OK;

failed:
    /* The owner has not started, so none of these resources can be borrowed
     * by a class callback. Unwind even partially completed function setup. */
    usbx_net_init_abort();
    usbx_display_init_abort();
    usbx_audio_init_abort();
    usbx_hid_init_abort();
    if (s.req) vQueueDelete(s.req);
    s.req = NULL;
    if (s.phy) {
        esp_err_t cleanup = usb_del_phy(s.phy);
        if (cleanup == ESP_OK) s.phy = NULL;
        else {
            ESP_LOGE(TAG, "USB PHY cleanup failed: %d; reset required", cleanup);
            err = cleanup;
        }
    }
    taskENTER_CRITICAL(&s.request_mux);
    s.task = NULL;
    s.initializing = false;
    taskEXIT_CRITICAL(&s.request_mux);
    ESP_LOGE(TAG, "USB setup failed: %d", err);
    return err;
}

esp_err_t usbx_switch(usbx_mode_t mode)
{
    ESP_RETURN_ON_FALSE(mode == USBX_NONE || usbx_supported(mode), ESP_ERR_NOT_SUPPORTED, TAG, "mode %d", mode);
    taskENTER_CRITICAL(&s.request_mux);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s.initializing && s.task) {
        err = xQueueSend(s.req, &mode, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
        if (err == ESP_OK) {
            s.mode = mode;
            s.link = mode == USBX_NONE ? USBX_OFF : USBX_LINKING;
            s.link_t0 = esp_timer_get_time();
        }
    }
    taskEXIT_CRITICAL(&s.request_mux);
    return err;
}

esp_err_t usbx_camera_refresh(void)
{
    usbx_mode_t request = CAMERA_REFRESH_REQUEST;
    taskENTER_CRITICAL(&s.request_mux);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!s.initializing && s.task && s.mode == USBX_CAMERA)
        err = xQueueSend(s.req, &request, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
    taskEXIT_CRITICAL(&s.request_mux);
    return err;
}

void usbx_get_state(usbx_state_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    taskENTER_CRITICAL(&s.request_mux);
    out->mode = s.mode;
    out->link = s.link;
    bool mounted = s.mounted;
    taskEXIT_CRITICAL(&s.request_mux);
    usbx_audio_state(out);
    usbx_display_state(out);
    usbx_video_state(out);
    usbx_net_state(out, mounted && !tud_suspended());
    usbx_storage_state(out);
}

void usbx_set_local_mute(bool mic, bool muted)
{
    usbx_audio_local_mute(mic, muted);
}

/* ---- device callbacks -------------------------------------------------- */
void tud_event_hook_cb(uint8_t rhport, uint32_t eventid, bool in_isr)
{
    (void)in_isr;
    if (rhport == BOARD_TUD_RHPORT && eventid == DCD_EVENT_BUS_RESET) {
        portENTER_CRITICAL_SAFE(&s.request_mux);
        s.mounted = false;
        if (s.link == USBX_LINKED) {
            s.link_t0 = esp_timer_get_time();
            s.link = USBX_LINKING;
        }
        portEXIT_CRITICAL_SAFE(&s.request_mux);
        // S31 posts a genuine reset from ENUMDNE on core0. Its USB task also
        // runs on core0, so this IRQ hook closes producer gates before that
        // task can reset class state. This ordering is not a guarantee for
        // arbitrary events injected by a task on another core.
        usbx_audio_bus_reset();
        usbx_hid_bus_reset();
        usbx_storage_bus_reset();
    }
}

/* The remaining device callbacks run in the USB task. */
void tud_mount_cb(void)
{
    /* A bus reset can reconfigure the device without an unmount callback.
     * Clear the old DISPLAY parser and touches in the USB task before RX. */
    if (g_usbx_desc_mode == USBX_DISPLAY) usbx_display_reset();
    taskENTER_CRITICAL(&s.request_mux);
    s.mounted = true;
    taskEXIT_CRITICAL(&s.request_mux);
    usbx_hid_mount();
    ESP_LOGI(TAG, "mounted as mode %d", g_usbx_desc_mode);
}

void tud_umount_cb(void)
{
    taskENTER_CRITICAL(&s.request_mux);
    s.mounted = false;
    taskEXIT_CRITICAL(&s.request_mux);
    usbx_audio_bus_reset();
    usbx_hid_reset();
    usbx_display_reset();
    usbx_video_reset();
    usbx_net_reset();
    usbx_storage_bus_reset();
}

void tud_suspend_cb(bool remote_wakeup_en)
{
    (void)remote_wakeup_en;
    /* USB suspend retains configuration, alternate settings and pending bulk
     * transfers. Pause workers without withdrawing the negotiated streams. */
    usbx_audio_suspend(true);
    usbx_video_suspend(true);
}

void tud_resume_cb(void)
{
    usbx_audio_suspend(false);
    usbx_video_suspend(false);
}
