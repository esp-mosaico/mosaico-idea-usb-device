// SPDX-License-Identifier: Apache-2.0
// NETWORK: TinyUSB CDC-NCM glue. Frames for the PC wait in a queue that the
// USB task copies into NTBs; frames from the PC go straight to the bridge.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "device/usbd_pvt.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "usbx_priv.h"

static const char *TAG = "usbx_net";

/* Wi-Fi hands over at most this many receive buffers before they come back. */
#define QUEUE_LEN 24

typedef struct {
    const void *frame;
    uint16_t len;
    uint32_t at_us; /* queued */
    void *token;
} item_t;

static struct {
    QueueHandle_t q;
    portMUX_TYPE mux;
    usbx_net_rx_t rx;
    usbx_net_release_t release;
    void *ctx;
    atomic_bool link, kick;
    bool link_sent; /* what the PC was last told */
    atomic_bool rx_again; /* the bridge was busy: offer the held frame again */
    atomic_uint to_pc, from_pc, lost, deepest;
    atomic_uint frames, wait_us, full; /* sent to the PC, their time queued, no NTB room */
    atomic_bool in_flight;             /* an NTB (or its ZLP) is on the IN endpoint */
    atomic_uint in_since, in_xfers, in_busy_us;
    char mac[13];
} s = {.mux = portMUX_INITIALIZER_UNLOCKED};

static void service(void);

/* TinyUSB's ECM/RNDIS glue declares it; NCM reads the address from the
 * iMACAddress string instead. */
uint8_t tud_network_mac_address[6];

esp_err_t usbx_net_init(void)
{
    s.q = xQueueCreate(QUEUE_LEN, sizeof(item_t));
    ESP_RETURN_ON_FALSE(s.q, ESP_ERR_NO_MEM, TAG, "queue");
    snprintf(s.mac, sizeof(s.mac), "020000000000");
    return ESP_OK;
}

void usbx_net_init_abort(void)
{
    if (s.q) vQueueDelete(s.q);
    s.q = NULL;
}

void usbx_net_set_io(usbx_net_rx_t rx, usbx_net_release_t release, void *ctx)
{
    s.ctx = ctx;
    s.release = release;
    s.rx = rx;
}

void usbx_net_set_mac(const uint8_t mac[6])
{
    memcpy(tud_network_mac_address, mac, 6);
    snprintf(s.mac, sizeof(s.mac), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

const char *usbx_net_mac_string(void)
{
    return s.mac;
}

/* tud_task only returns after a quiet spell, which a busy link never has. */
static void wake(void *param)
{
    (void)param;
    service();
}

static void nudge(void)
{
    if (!atomic_exchange(&s.kick, true)) {
        if (!usbx_defer(wake, NULL)) atomic_store(&s.kick, false);
    }
}

void usbx_net_link(bool up)
{
    atomic_store(&s.link, up);
    if (g_usbx_desc_mode == USBX_NETWORK) {
        nudge();
    }
}

void usbx_net_send(const void *frame, uint16_t len, void *token)
{
    item_t it = {frame, len, (uint32_t)esp_timer_get_time(), token};
    usbx_net_release_t rel = NULL;
    void *ctx = NULL;
    bool queued = false;
    unsigned depth = 0;
    taskENTER_CRITICAL(&s.mux);
    rel = s.release;
    ctx = s.ctx;
    if (g_usbx_desc_mode == USBX_NETWORK && s.q && rel && frame && len && len <= CFG_TUD_NET_MTU) {
        if (xQueueSend(s.q, &it, 0) == pdTRUE) {
            queued = true;
            depth = uxQueueMessagesWaiting(s.q);
        } else {
            atomic_fetch_add(&s.lost, 1);
        }
    }
    taskEXIT_CRITICAL(&s.mux);
    if (!queued) {
        if (rel) {
            rel(token, ctx);
        }
        return;
    }
    unsigned prev = atomic_load(&s.deepest);
    while (depth > prev && !atomic_compare_exchange_weak(&s.deepest, &prev, depth)) {
    }
    nudge();
}

/* also catches a frame queued just as the mode changed */
static void drop_queued(void)
{
    for (;;) {
        item_t it;
        usbx_net_release_t rel = NULL;
        void *ctx = NULL;
        bool have = false;
        taskENTER_CRITICAL(&s.mux);
        if (s.q && xQueueReceive(s.q, &it, 0) == pdTRUE) {
            rel = s.release;
            ctx = s.ctx;
            have = true;
        }
        taskEXIT_CRITICAL(&s.mux);
        if (!have) {
            break;
        }
        if (rel) {
            rel(it.token, ctx);
        }
    }
}

void usbx_net_reset(void)
{
    drop_queued();
    atomic_store(&s.kick, false);
    atomic_store(&s.rx_again, false);
    atomic_store(&s.in_flight, false);
}

void usbx_net_rx_room(void)
{
    if (atomic_load(&s.rx_again)) {
        nudge();
    }
}

void usbx_net_poll(void)
{
    service();
}

/* After anything that may have started an IN transfer (USB task only). */
static void note_in(void)
{
    if (!atomic_load(&s.in_flight) && usbd_edpt_busy(BOARD_TUD_RHPORT, USBX_NET_EP_IN)) {
        atomic_store(&s.in_since, (uint32_t)esp_timer_get_time());
        atomic_store(&s.in_flight, true);
    }
}

static void service(void)
{
    atomic_store(&s.kick, false);
    if (g_usbx_desc_mode != USBX_NETWORK || !tud_ready()) {
        drop_queued();
        return;
    }
    bool up = atomic_load(&s.link);
    if (up != s.link_sent) {
        tud_network_link_state(BOARD_TUD_RHPORT, up);
        s.link_sent = up;
    }
    if (atomic_exchange(&s.rx_again, false)) {
        tud_network_recv_renew();
    }
    item_t it;
    while (xQueuePeek(s.q, &it, 0) == pdTRUE) {
        if (!tud_network_can_xmit(it.len)) {
            atomic_fetch_add(&s.full, 1);
            note_in();
            break;
        }
        xQueueReceive(s.q, &it, 0);
        tud_network_xmit(&it, 0);
        note_in();
        atomic_fetch_add(&s.to_pc, it.len);
        atomic_fetch_add(&s.frames, 1);
        atomic_fetch_add(&s.wait_us, (uint32_t)esp_timer_get_time() - it.at_us);
        if (s.release) {
            s.release(it.token, s.ctx);
        }
    }
}

void usbx_net_state(usbx_state_t *out, bool mounted)
{
    out->net_host = mounted && g_usbx_desc_mode == USBX_NETWORK;
    out->net_to_pc = atomic_load(&s.to_pc);
    out->net_from_pc = atomic_load(&s.from_pc);
    out->net_lost = atomic_load(&s.lost);
    out->net_deepest = atomic_load(&s.deepest);
    out->net_frames = atomic_load(&s.frames);
    out->net_wait_us = atomic_load(&s.wait_us);
    out->net_full = atomic_load(&s.full);
    out->net_in_xfers = atomic_load(&s.in_xfers);
    out->net_in_busy_us = atomic_load(&s.in_busy_us);
}

/* ---- NCM class driver wrapper ---------------------------------------------- */
/* TinyUSB's NCM driver has no hook for a finished IN transfer, and its open
 * claims whatever interface it is offered (built in, it is tried last). */
static uint16_t ncm_open(uint8_t rhport, const tusb_desc_interface_t *itf, uint16_t max_len)
{
    if (itf->bInterfaceClass != TUSB_CLASS_CDC ||
        itf->bInterfaceSubClass != CDC_COMM_SUBCLASS_NETWORK_CONTROL_MODEL) {
        return 0;
    }
    return netd_open(rhport, itf, max_len);
}

static bool ncm_xfer_isr(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t len)
{
    (void)rhport;
    (void)result;
    (void)len;
    if (ep_addr == USBX_NET_EP_IN && atomic_exchange(&s.in_flight, false)) {
        atomic_fetch_add(&s.in_busy_us, (uint32_t)esp_timer_get_time() - atomic_load(&s.in_since));
        atomic_fetch_add(&s.in_xfers, 1);
    }
    return false;
}

static bool ncm_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t len)
{
    bool ok = netd_xfer_cb(rhport, ep_addr, result, len);
    if (ep_addr == USBX_NET_EP_IN) {
        note_in();
        service(); /* an NTB just came free */
    }
    return ok;
}

static const usbd_class_driver_t k_ncm = {
    .name = "NCM",
    .init = netd_init,
    .deinit = netd_deinit,
    .reset = netd_reset,
    .open = ncm_open,
    .control_xfer_cb = netd_control_xfer_cb,
    .xfer_cb = ncm_xfer_cb,
    .xfer_isr = ncm_xfer_isr,
};

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &k_ncm;
}

/* ---- TinyUSB callbacks (USB task) ----------------------------------------- */
bool tud_network_default_link_state_cb(void)
{
    s.link_sent = atomic_load(&s.link);
    return s.link_sent;
}

void tud_network_init_cb(void)
{
}

bool tud_network_recv_cb(const uint8_t *src, uint16_t size)
{
    if (g_usbx_desc_mode == USBX_NETWORK && s.rx) {
        if (!s.rx(src, size, s.ctx)) {
            atomic_store(&s.rx_again, true);
            return false;
        }
        atomic_fetch_add(&s.from_pc, size);
    }
    tud_network_recv_renew();
    return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg)
{
    (void)arg;
    const item_t *it = ref;
    memcpy(dst, it->frame, it->len);
    return it->len;
}
