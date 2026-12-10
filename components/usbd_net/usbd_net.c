// SPDX-License-Identifier: Apache-2.0
#include "usbd_net.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_iris.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_private/wifi.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mdns.h"
#include "mosaico_shared.h"
#include "nvs.h"
#ifndef USBD_NET_HAS_USBX
#define USBD_NET_HAS_USBX 1
#endif
#if USBD_NET_HAS_USBX
#include "usbx_core.h"
#include "usbx_net.h"
#endif

static const char *TAG = "usbd_net";

#define RETRY_MS 3000
/* Board-side joins: a new network gets this long, retried every TRY_MS, before
 * the station goes back to the saved one. */
#define JOIN_MS 20000
#define TRY_MS 1000
#define SCAN_TRIES 5
#define DEFAULT_NVS_NS "port"
#define DEFAULT_MDNS_PREFIX "port"
#define DEFAULT_SNTP_SERVER "ntp.aliyun.com"
#define DEFAULT_TZ "CST-8"
#define DEFAULT_STOP_PAYLOAD "PORT STOP"
/* Seconds without a PC on the card before the board takes the station back. */
#define PC_GONE_S 3
/* NETWORK page sparklines: Mbps per lit cell */
#define RX_CELL_KBPS 5000
#define TX_CELL_KBPS 2000
/* While the PC has the station the board's log cannot leave it, so a bridge
 * session is tallied every REPORT_S seconds and logged once the board is back. */
#define REPORT_S 5
#define REPORT_N 36
#if USBD_NET_HAS_USBX
typedef struct {
    int at_s;
    uint32_t to_pc, from_pc, lost, pc_frames, held, held_us, held_max_us, tx_err;
    uint32_t usb_frames, usb_wait_us, usb_full, usb_xfers, usb_busy_us;
} tally_t;
#endif

static struct {
    char nvs_ns[16];
    char mdns_prefix[16];
    char sntp_server[64];
    char tz[32];
    uint16_t stop_port;
    char stop_payload[32];
    esp_netif_t *sta;
    esp_timer_handle_t retry, sample, handover, work, deadline;
    volatile bool wifi_up;
    volatile bool connected;  /* the board's own IP link */
    volatile bool associated; /* the Wi-Fi link */
    volatile int state;
    bool mdns_up, sntp_up;
    uint8_t wifi_gen; /* of the joined link, 0 if older than 802.11n */
    char ssid[33];    /* the network the station is set to (a join's while it runs) */
    char ip[16];
    /* Wi-Fi page, under wlock. Requests are run by work_cb (esp_timer task). */
    SemaphoreHandle_t wlock;
    bool want_scan, want_join, want_forget, want_cancel, want_reconnect;
    uint32_t request_epoch, active_epoch;
    char req_ssid[33], req_pass[USBD_PASS_MAX + 1];
    bool trying, joined_now; /* a join runs; its handshake succeeded */
    uint8_t fail_now;        /* usbd_join_fail_t the event task saw */
    uint8_t last_reason;
    int64_t try_until_us;
    char try_pass[USBD_PASS_MAX + 1];
    uint8_t join, join_fail, join_gen;
    char join_ssid[33];
    bool scanning;
    int scan_tries;
    uint8_t scan_gen;
    int n_aps;
    usbd_ap_t aps[USBD_APS];
    SemaphoreHandle_t lock; /* sharing, bridged */
    volatile bool sharing;  /* NETWORK is the USB function */
    volatile bool bridged;  /* the PC has the station */
    atomic_bool claim;      /* a PC frame asked for the station */
    int pc_gone_s;
    /* PC frames sent, and those that waited for a Wi-Fi TX buffer, how long */
    atomic_uint pc_frames, held, held_us, held_max_us, tx_err;
    int64_t held_since; /* USB task */
#if USBD_NET_HAS_USBX
    tally_t marks[REPORT_N + 1]; /* under s.lock */
    int n_marks, bridged_s, report_wait;
    bool report_due;
#endif
    void (*stop_cb)(void *ctx);
    void *stop_ctx;
    portMUX_TYPE mux; /* traffic */
    uint32_t last_to_pc, last_from_pc;
    uint32_t rx_kbps, tx_kbps;
    uint64_t rx_bytes, tx_bytes;
    uint8_t rx_hist[USBD_HIST], tx_hist[USBD_HIST];
} s = {
    .nvs_ns = DEFAULT_NVS_NS,
    .mdns_prefix = DEFAULT_MDNS_PREFIX,
    .sntp_server = DEFAULT_SNTP_SERVER,
    .tz = DEFAULT_TZ,
    .stop_port = USBD_NET_STOP_PORT,
    .stop_payload = DEFAULT_STOP_PAYLOAD,
    .mux = portMUX_INITIALIZER_UNLOCKED,
};

static const char *active_nvs_ns(void)
{
    return s.nvs_ns[0] ? s.nvs_ns : DEFAULT_NVS_NS;
}

static void kick(uint32_t delay_ms)
{
    esp_timer_stop(s.work);
    esp_timer_start_once(s.work, (uint64_t)delay_ms * 1000);
}

/* A scan owns the radio until it ends; SCAN_DONE resumes the retries. */
static void retry_cb(void *arg)
{
    (void)arg;
    bool should_connect = false;
    if (s.wlock) {
        xSemaphoreTake(s.wlock, portMAX_DELAY);
        should_connect = !s.scanning && s.ssid[0] != 0;
        xSemaphoreGive(s.wlock);
    }
    if (should_connect) {
        esp_wifi_connect();
    }
}

static void start_mdns(void)
{
    if (s.mdns_up) {
        return;
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BASE);
    char host[32];
    snprintf(host, sizeof(host), "%s-%02x%02x", s.mdns_prefix[0] ? s.mdns_prefix : DEFAULT_MDNS_PREFIX, mac[4],
             mac[5]);
    if (mdns_init() != ESP_OK || mdns_hostname_set(host) != ESP_OK) {
        ESP_LOGW(TAG, "mDNS unavailable");
        return;
    }
    esp_err_t err = esp_iris_mdns_register(NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Iris mDNS registration failed (%s)", esp_err_to_name(err));
        return;
    }
    s.mdns_up = true;
    ESP_LOGI(TAG, "mDNS %s.local advertises ESP-Iris", host);
}

/* Time for the CLOCK sign. PORT has no time-zone setting: it shows China
 * Standard Time, like the rest of this Chinese-first UI. */
static void start_sntp(void)
{
    if (s.sntp_up) {
        return;
    }
    setenv("TZ", s.tz[0] ? s.tz : DEFAULT_TZ, 1);
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(s.sntp_server[0] ? s.sntp_server : DEFAULT_SNTP_SERVER);
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SNTP unavailable (%s)", esp_err_to_name(err));
        return;
    }
    s.sntp_up = true;
}

/* ---- bridge ----------------------------------------------------------------
 * Wi-Fi task: every frame the station receives goes to the PC. */
#if USBD_NET_HAS_USBX
static esp_err_t bridge_rx(void *buffer, uint16_t len, void *eb)
{
    usbx_net_send(buffer, len, eb);
    return ESP_OK;
}

static void bridge_release(void *token, void *ctx)
{
    (void)ctx;
    esp_wifi_internal_free_rx_buffer(token);
}

static bool is_stop(const uint8_t *f, uint16_t len)
{
    const char *k_stop = s.stop_payload[0] ? s.stop_payload : DEFAULT_STOP_PAYLOAD;
    const unsigned stop_len = (unsigned)strlen(k_stop);
    const uint16_t stop_port = s.stop_port ? s.stop_port : USBD_NET_STOP_PORT;
    if (len < 14 + 20 + 8 + stop_len || f[12] != 0x08 || f[13] != 0x00 || (f[14] >> 4) != 4 || f[14 + 9] != 17) {
        return false;
    }
    unsigned ihl = (f[14] & 0x0f) * 4u;
    if (ihl < 20 || len < 14 + ihl + 8 + stop_len) {
        return false;
    }
    const uint8_t *udp = f + 14 + ihl;
    return (udp[2] << 8 | udp[3]) == stop_port && memcmp(udp + 8, k_stop, stop_len) == 0;
}

/* Wi-Fi task, after every frame it sends: a TX buffer is free again. */
static void tx_done(uint8_t ifidx, uint8_t *data, uint16_t *data_len, bool ok)
{
    (void)ifidx;
    (void)data;
    (void)data_len;
    (void)ok;
    usbx_net_rx_room();
}

/* USB task: frames from the PC leave with the station's MAC address. */
static bool bridge_tx(const uint8_t *frame, uint16_t len, void *ctx)
{
    (void)ctx;
    if (is_stop(frame, len)) {
        ESP_LOGI(TAG, "the PC asked to stop sharing");
        if (s.stop_cb) {
            s.stop_cb(s.stop_ctx);
        }
        return true;
    }
    if (!s.sharing || !s.associated) {
        return true;
    }
    if (!s.bridged) {
        /* The PC's first frames are dropped while the board steps aside; it
         * retries (DHCP, neighbour discovery) once the station is its own. */
        bool asked = false;
        if (atomic_compare_exchange_strong(&s.claim, &asked, true)) {
            esp_timer_start_once(s.handover, 0);
        }
        return true;
    }
    esp_err_t err = esp_wifi_internal_tx(WIFI_IF_STA, (void *)frame, len);
    if (err == ESP_ERR_NO_MEM) {
        /* Out of Wi-Fi TX buffers: keep the frame and offer it again. */
        if (!s.held_since) {
            s.held_since = esp_timer_get_time();
            atomic_fetch_add(&s.held, 1);
        }
        return false;
    }
    if (s.held_since) {
        uint32_t us = (uint32_t)(esp_timer_get_time() - s.held_since);
        s.held_since = 0;
        atomic_fetch_add(&s.held_us, us);
        if (us > atomic_load(&s.held_max_us)) {
            atomic_store(&s.held_max_us, us);
        }
    }
    atomic_fetch_add(&s.pc_frames, 1);
    if (err != ESP_OK) {
        atomic_fetch_add(&s.tx_err, 1);
    }
    return true;
}

/* Under s.lock. The last slot keeps moving once the session outgrows them. */
static void mark(void)
{
    usbx_state_t u;
    usbx_get_state(&u);
    int i = s.n_marks < REPORT_N + 1 ? s.n_marks++ : REPORT_N;
    s.marks[i] = (tally_t){
        .at_s = s.bridged_s,
        .to_pc = u.net_to_pc,
        .from_pc = u.net_from_pc,
        .lost = u.net_lost,
        .pc_frames = atomic_load(&s.pc_frames),
        .held = atomic_load(&s.held),
        .held_us = atomic_load(&s.held_us),
        .held_max_us = atomic_exchange(&s.held_max_us, 0), /* this slice's */
        .tx_err = atomic_load(&s.tx_err),
        .usb_frames = u.net_frames,
        .usb_wait_us = u.net_wait_us,
        .usb_full = u.net_full,
        .usb_xfers = u.net_in_xfers,
        .usb_busy_us = u.net_in_busy_us,
    };
}

static void log_report(void)
{
    usbx_state_t u;
    usbx_get_state(&u);
    xSemaphoreTake(s.lock, portMAX_DELAY);
    ESP_LOGI(TAG, "bridge session: %d s; at most %u frames waited for the PC", s.bridged_s, (unsigned)u.net_deepest);
    for (int i = 1; i < s.n_marks; i++) {
        const tally_t *a = &s.marks[i - 1], *b = &s.marks[i];
        uint32_t held = b->held - a->held, sent = b->usb_frames - a->usb_frames;
        ESP_LOGI(TAG,
                 "bridge %3d-%3d s: to PC %u kB in %u frames (queued avg %u us, USB full %u, %u transfers "
                 "on the bus %u ms), lost %u; from PC %u frames %u kB, %u waited for Wi-Fi (avg %u us, max %u us), "
                 "refused %u",
                 a->at_s, b->at_s, (unsigned)((b->to_pc - a->to_pc) / 1000), (unsigned)sent,
                 (unsigned)(sent ? (b->usb_wait_us - a->usb_wait_us) / sent : 0), (unsigned)(b->usb_full - a->usb_full),
                 (unsigned)(b->usb_xfers - a->usb_xfers), (unsigned)((b->usb_busy_us - a->usb_busy_us) / 1000),
                 (unsigned)(b->lost - a->lost), (unsigned)(b->pc_frames - a->pc_frames),
                 (unsigned)((b->from_pc - a->from_pc) / 1000), (unsigned)held,
                 (unsigned)(held ? (b->held_us - a->held_us) / held : 0), (unsigned)b->held_max_us,
                 (unsigned)(b->tx_err - a->tx_err));
    }
    xSemaphoreGive(s.lock);
}

/* Under s.lock, with the station associated. */
static void own_link_down(void)
{
    esp_wifi_internal_reg_rxcb(WIFI_IF_STA, bridge_rx);
    esp_netif_action_disconnected(s.sta, NULL, 0, NULL);
    portENTER_CRITICAL(&s.mux);
    s.connected = false;
    s.ip[0] = 0;
    portEXIT_CRITICAL(&s.mux);
}

static void own_link_up(void)
{
    esp_wifi_register_if_rxcb(esp_netif_get_io_driver(s.sta), esp_netif_receive, s.sta);
    esp_netif_action_connected(s.sta, NULL, 0, NULL);
}

/* Under s.lock. */
static void give_back(const char *why)
{
    if (s.bridged) {
        mark();
        s.bridged = false;
        s.report_due = true;
        s.report_wait = 0;
        if (s.associated) {
            own_link_up();
        }
        ESP_LOGI(TAG, "%s: %s is the board's again", why, s.ssid);
    }
}

/* esp_timer task, after a PC frame while the board still had the station. */
static void handover_cb(void *arg)
{
    (void)arg;
    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (s.sharing && s.associated && !s.bridged) {
        own_link_down();
        s.pc_gone_s = 0;
        s.bridged_s = 0;
        s.n_marks = 0;
        s.held_since = 0;
        s.report_due = false;
        s.bridged = true;
        mark();
        ESP_LOGI(TAG, "the PC took %s; the board's own link is down", s.ssid);
    }
    atomic_store(&s.claim, false);
    xSemaphoreGive(s.lock);
}

void usbd_net_share(bool on)
{
    if (!s.lock) {
        return;
    }
    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (on != s.sharing) {
        s.sharing = on;
        if (on) {
            ESP_LOGI(TAG, "offering %s to the PC", s.ssid);
        } else {
            give_back("NETWORK ended");
        }
    }
    xSemaphoreGive(s.lock);
}

void usbd_net_set_stop_cb(void (*cb)(void *ctx), void *ctx)
{
    s.stop_ctx = ctx;
    s.stop_cb = cb;
}

static uint8_t cells(uint32_t kbps, uint32_t per_cell, uint8_t max)
{
    uint32_t n = (kbps + per_cell - 1) / per_cell;
    return (uint8_t)(n > max ? max : n);
}

static void sample_cb(void *arg)
{
    (void)arg;
    usbx_state_t u;
    usbx_get_state(&u);
    uint32_t to_pc = u.net_to_pc - s.last_to_pc, from_pc = u.net_from_pc - s.last_from_pc;
    s.last_to_pc = u.net_to_pc;
    s.last_from_pc = u.net_from_pc;
    portENTER_CRITICAL(&s.mux);
    s.rx_kbps = to_pc / 125;
    s.tx_kbps = from_pc / 125;
    s.rx_bytes += to_pc;
    s.tx_bytes += from_pc;
    memmove(s.rx_hist, s.rx_hist + 1, USBD_HIST - 1);
    memmove(s.tx_hist, s.tx_hist + 1, USBD_HIST - 1);
    s.rx_hist[USBD_HIST - 1] = cells(s.rx_kbps, RX_CELL_KBPS, 6);
    s.tx_hist[USBD_HIST - 1] = cells(s.tx_kbps, TX_CELL_KBPS, 3);
    portEXIT_CRITICAL(&s.mux);
    bool do_report = false;
    xSemaphoreTake(s.lock, portMAX_DELAY);
    if (s.bridged) {
        if (++s.bridged_s % REPORT_S == 0) {
            mark();
        }
        s.pc_gone_s = u.net_host ? 0 : s.pc_gone_s + 1;
        if (s.pc_gone_s >= PC_GONE_S) {
            give_back("the PC left");
        }
    } else if (s.report_due && s.connected && ++s.report_wait >= 3) {
        s.report_due = false;
        do_report = true;
    }
    xSemaphoreGive(s.lock);
    if (do_report) {
        log_report();
    }
}
#else
void usbd_net_share(bool on)
{
    (void)on;
}

void usbd_net_set_stop_cb(void (*cb)(void *ctx), void *ctx)
{
    s.stop_ctx = ctx;
    s.stop_cb = cb;
}
#endif

void usbd_net_snapshot(usbd_snapshot_t *out)
{
    bool net_host = false;
#if USBD_NET_HAS_USBX
    usbx_state_t u;
    usbx_get_state(&u);
    net_host = u.net_host;
#endif
    out->ssid[0] = out->join_ssid[0] = 0;
    out->wifi_scanning = false;
    out->scan_gen = out->join_gen = out->join = out->join_fail = 0;
    if (s.wlock) {
        xSemaphoreTake(s.wlock, portMAX_DELAY);
        snprintf(out->ssid, sizeof(out->ssid), "%s", s.ssid);
        out->wifi_scanning = s.scanning || s.want_scan;
        out->scan_gen = s.scan_gen;
        out->join_gen = s.join_gen;
        out->join = s.join;
        out->join_fail = s.join_fail;
        snprintf(out->join_ssid, sizeof(out->join_ssid), "%s", s.join_ssid);
        xSemaphoreGive(s.wlock);
    }
    out->wifi_saved = out->ssid[0] != 0;
    out->wifi_connected = s.associated;
    out->host_up = net_host && s.bridged && s.associated;
    out->bt_on = false;
    out->rssi = usbd_net_rssi();
    out->channel = usbd_net_channel();
    out->wifi_gen = s.wifi_gen;
    portENTER_CRITICAL(&s.mux);
    out->rx_kbps = s.rx_kbps;
    out->tx_kbps = s.tx_kbps;
    out->rx_bytes = s.rx_bytes;
    out->tx_bytes = s.tx_bytes;
    memcpy(out->rx_hist, s.rx_hist, sizeof(out->rx_hist));
    memcpy(out->tx_hist, s.tx_hist, sizeof(out->tx_hist));
    portEXIT_CRITICAL(&s.mux);
}

/* ---- station ---------------------------------------------------------------- */
static bool same_ssid(const uint8_t *ssid, uint8_t len, const char *want)
{
    return len == strnlen(want, 32) && memcmp(ssid, want, len) == 0;
}

static uint8_t fail_kind(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return PJF_PASSWORD;
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return PJF_NOT_FOUND;
    default:
        return PJF_OTHER;
    }
}

static void retry_in(uint32_t ms)
{
    esp_timer_stop(s.retry);
    esp_timer_start_once(s.retry, (uint64_t)ms * 1000);
}

static int ap_cmp(const void *a, const void *b)
{
    return ((const usbd_ap_t *)b)->rssi - ((const usbd_ap_t *)a)->rssi;
}

/* Event task. One entry per name (its strongest access point); hidden networks
 * are left out. The records live on the heap: the event task's stack is small. */
static void __attribute__((noinline)) scan_done(void)
{
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    n = n > 64 ? 64 : n;
    wifi_ap_record_t *rec = n ? heap_caps_calloc(n, sizeof(*rec), MALLOC_CAP_SPIRAM) : NULL;
    if (!rec || esp_wifi_scan_get_ap_records(&n, rec) != ESP_OK) {
        n = 0;
        esp_wifi_clear_ap_list();
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    s.n_aps = 0;
    for (int i = 0; i < n; i++) {
        const char *name = (const char *)rec[i].ssid;
        if (!name[0]) {
            continue;
        }
        int j = 0;
        while (j < s.n_aps && strcmp(s.aps[j].ssid, name) != 0) {
            j++;
        }
        if (j == s.n_aps && s.n_aps < USBD_APS) {
            s.n_aps++;
        } else if (j == s.n_aps) {
            /* full: the weakest makes room */
            j = 0;
            for (int k = 1; k < s.n_aps; k++) {
                j = s.aps[k].rssi < s.aps[j].rssi ? k : j;
            }
            if (rec[i].rssi <= s.aps[j].rssi) {
                continue;
            }
        } else if (rec[i].rssi <= s.aps[j].rssi) {
            continue;
        }
        snprintf(s.aps[j].ssid, sizeof(s.aps[j].ssid), "%s", name);
        s.aps[j].rssi = rec[i].rssi;
        s.aps[j].open = rec[i].authmode == WIFI_AUTH_OPEN;
    }
    qsort(s.aps, (size_t)s.n_aps, sizeof(s.aps[0]), ap_cmp);
    s.scanning = false;
    s.scan_tries = 0;
    s.scan_gen++;
    int found = s.n_aps;
    bool has_target = s.ssid[0] != 0;
    xSemaphoreGive(s.wlock);
    free(rec);
    ESP_LOGI(TAG, "scan: %d networks", found);
    if (!s.associated && has_target) {
        retry_in(200);
    }
    kick(0);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s.ssid[0]) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (s.scanning) {
            scan_done();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *ev = data;
        s.associated = false;
        s.wifi_gen = 0;
#if USBD_NET_HAS_USBX
        usbx_net_link(false);
#endif
        portENTER_CRITICAL(&s.mux);
        s.connected = false;
        s.ip[0] = 0;
        portEXIT_CRITICAL(&s.mux);
        uint32_t wait_ms = RETRY_MS;
        xSemaphoreTake(s.wlock, portMAX_DELAY);
        /* the network left behind by a join reports here too: not the join's */
        if (s.trying && s.active_epoch == s.request_epoch && same_ssid(ev->ssid, ev->ssid_len, s.ssid)) {
            s.last_reason = ev->reason;
            if (fail_kind(ev->reason) == PJF_PASSWORD) {
                s.fail_now = PJF_PASSWORD;
            }
            wait_ms = TRY_MS;
        }
        bool failed = s.fail_now != PJF_NONE, target = s.ssid[0] != 0;
        xSemaphoreGive(s.wlock);
        if (failed) {
            kick(0);
        } else if (target) {
            s.state = 1;
            retry_in(wait_ms);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = data;
        char ip_buf[16];
        snprintf(ip_buf, sizeof(ip_buf), IPSTR, IP2STR(&ev->ip_info.ip));
        portENTER_CRITICAL(&s.mux);
        memcpy(s.ip, ip_buf, sizeof(s.ip));
        s.connected = true;
        portEXIT_CRITICAL(&s.mux);
        static const char *const k_phy[] = {"LR", "11b", "11g", "11a", "HT20", "HT40", "HE20", "VHT20"};
        static const uint8_t k_gen[] = {0, 0, 0, 0, 4, 4, 6, 5};
        wifi_phy_mode_t phy = WIFI_PHY_MODE_LR;
        bool known = esp_wifi_sta_get_negotiated_phymode(&phy) == ESP_OK && phy < sizeof(k_phy) / sizeof(k_phy[0]);
        s.wifi_gen = known ? k_gen[phy] : 0;
        ESP_LOGI(TAG, "Wi-Fi %s (%s), IP %s", s.ssid, known ? k_phy[phy] : "?", ip_buf);
        start_mdns();
        start_sntp();
    }
}

/* Registered after the default Wi-Fi handlers, so it runs after the one that
 * gives the station back to the IP stack on every (re)connect. */
static void on_connected(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    const wifi_event_sta_connected_t *ev = data;
    xSemaphoreTake(s.lock, portMAX_DELAY);
    s.associated = true;
#if USBD_NET_HAS_USBX
    if (s.bridged) {
        own_link_down();
    }
#endif
    xSemaphoreGive(s.lock);
#if USBD_NET_HAS_USBX
    usbx_net_link(true);
#endif
    /* The handshake proved the password; the IP may never come while the PC
     * has the station. */
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    bool joined = s.trying && s.active_epoch == s.request_epoch && same_ssid(ev->ssid, ev->ssid_len, s.ssid);
    s.joined_now |= joined;
    xSemaphoreGive(s.wlock);
    if (joined) {
        kick(0);
    }
}

/* ---- networks chosen on the board --------------------------------------------
 * PORT's own choice (NVS "port") wins over the network saved in Vibe Mode, which
 * PORT only reads. A forgotten choice is kept as an empty name, so neither is
 * joined until another network is picked. Returns 0 none, 1 PORT, 2 Vibe Mode. */
static int load_saved(char *ssid, char *pass)
{
    ssid[0] = pass[0] = 0;
    nvs_handle_t h;
    if (nvs_open(active_nvs_ns(), NVS_READONLY, &h) == ESP_OK) {
        size_t n = 33, m = USBD_PASS_MAX + 1;
        esp_err_t err = nvs_get_str(h, "wifi_ssid", ssid, &n);
        if (err == ESP_OK && nvs_get_str(h, "wifi_pass", pass, &m) != ESP_OK) {
            pass[0] = 0;
        }
        nvs_close(h);
        if (err == ESP_OK) {
            return ssid[0] ? 1 : 0;
        }
        ssid[0] = 0;
    }
    if (mosaico_shared_get("wifi_ssid", ssid, 33) != ESP_OK || !ssid[0]) {
        ssid[0] = 0;
        return 0;
    }
    if (mosaico_shared_get("wifi_password", pass, USBD_PASS_MAX + 1) != ESP_OK) {
        pass[0] = 0;
    }
    return 2;
}

static void save_network(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(active_nvs_ns(), NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_str(h, "wifi_ssid", ssid);
        if (err == ESP_OK) {
            err = pass ? nvs_set_str(h, "wifi_pass", pass) : nvs_erase_key(h, "wifi_pass");
            err = err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
        }
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "saving the Wi-Fi choice failed (%s)", esp_err_to_name(err));
    }
}

static esp_err_t apply_config(const char *ssid, const char *pass)
{
    wifi_config_t wc = {0};
    /* 32-byte names and 64-digit hex keys fill the arrays without a NUL */
    memcpy(wc.sta.ssid, ssid, strnlen(ssid, sizeof(wc.sta.ssid)));
    memcpy(wc.sta.password, pass, strnlen(pass, sizeof(wc.sta.password)));
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    memset(&wc, 0, sizeof(wc));
    return err;
}

static void set_target(const char *ssid)
{
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    snprintf(s.ssid, sizeof(s.ssid), "%s", ssid);
    xSemaphoreGive(s.wlock);
}

static void join_now(const char *ssid, const char *pass, uint32_t epoch)
{
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (epoch != s.request_epoch || s.join != PJ_TRYING) {
        xSemaphoreGive(s.wlock);
        return;
    }
    s.active_epoch = epoch;
    s.trying = true;
    s.joined_now = false;
    s.fail_now = PJF_NONE;
    s.last_reason = 0;
    s.try_until_us = esp_timer_get_time() + JOIN_MS * 1000LL;
    snprintf(s.ssid, sizeof(s.ssid), "%s", ssid);
    snprintf(s.try_pass, sizeof(s.try_pass), "%s", pass);
    bool was_scanning = s.scanning;
    xSemaphoreGive(s.wlock);
    esp_timer_stop(s.retry);
    if (was_scanning) {
        /* esp_wifi_scan_stop() may suppress WIFI_EVENT_SCAN_DONE; clear
         * scanning state so retries and future scans cannot wedge. */
        (void)esp_wifi_scan_stop();
        xSemaphoreTake(s.wlock, portMAX_DELAY);
        if (s.scanning) {
            s.scanning = false;
            s.scan_tries = 0;
            s.scan_gen++;
        }
        xSemaphoreGive(s.wlock);
    }
    s.state = 1;
    ESP_LOGI(TAG, "joining %s from the board", ssid);
    esp_wifi_disconnect();
    esp_err_t err = apply_config(ssid, pass);
    if (err == ESP_OK) {
        err = esp_wifi_connect();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "join did not start (%s)", esp_err_to_name(err));
        retry_in(TRY_MS);
    }
    esp_timer_stop(s.deadline);
    esp_timer_start_once(s.deadline, JOIN_MS * 1000ULL);
}

static void joined(uint32_t epoch)
{
    char ssid[33], pass[USBD_PASS_MAX + 1];
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (!s.trying || epoch != s.active_epoch || epoch != s.request_epoch) {
        xSemaphoreGive(s.wlock);
        return;
    }
    snprintf(ssid, sizeof(ssid), "%s", s.ssid);
    memcpy(pass, s.try_pass, sizeof(pass));
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.trying = false;
    s.join = PJ_JOINED;
    xSemaphoreGive(s.wlock);
    esp_timer_stop(s.deadline);
    save_network(ssid, pass);
    memset(pass, 0, sizeof(pass));
    ESP_LOGI(TAG, "joined %s; saved on PORT", ssid);
}

/* Back to the saved network, if any. */
static void join_failed(uint8_t why, uint32_t epoch)
{
    char ssid[33], pass[USBD_PASS_MAX + 1];
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (!s.trying || epoch != s.active_epoch || epoch != s.request_epoch) {
        xSemaphoreGive(s.wlock);
        return;
    }
    ESP_LOGW(TAG, "joining %s failed (%s, last reason %u)", s.ssid,
             why == PJF_PASSWORD    ? "password"
             : why == PJF_NOT_FOUND ? "not found"
                                    : "other",
             (unsigned)s.last_reason);
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.trying = false;
    s.join = PJ_FAILED;
    s.join_fail = why;
    xSemaphoreGive(s.wlock);
    esp_timer_stop(s.deadline);
    esp_timer_stop(s.retry);
    esp_wifi_disconnect();
    bool saved = load_saved(ssid, pass) != 0;
    set_target(ssid);
    if (saved && apply_config(ssid, pass) == ESP_OK) {
        s.state = 1;
        esp_wifi_connect();
    } else {
        s.state = 0;
    }
    memset(pass, 0, sizeof(pass));
}

static void forget_now(uint32_t epoch)
{
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (epoch != s.request_epoch) {
        xSemaphoreGive(s.wlock);
        return;
    }
    ESP_LOGI(TAG, "forgot %s; offline until a network is picked", s.ssid[0] ? s.ssid : "the network");
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.trying = false;
    s.ssid[0] = 0;
    s.join = PJ_IDLE;
    xSemaphoreGive(s.wlock);
    save_network("", NULL);
    esp_timer_stop(s.deadline);
    esp_timer_stop(s.retry);
    esp_wifi_disconnect();
    s.state = 0;
}

/* A cancelled UI request cannot publish a later join result or save its key. */
static void cancel_now(uint32_t epoch)
{
    char ssid[33], pass[USBD_PASS_MAX + 1];
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (epoch != s.request_epoch) {
        xSemaphoreGive(s.wlock);
        return;
    }
    s.trying = s.joined_now = false;
    s.join = PJ_IDLE;
    s.join_fail = s.fail_now = PJF_NONE;
    memset(s.try_pass, 0, sizeof(s.try_pass));
    xSemaphoreGive(s.wlock);
    esp_timer_stop(s.deadline);
    esp_timer_stop(s.retry);
    esp_wifi_disconnect();
    bool saved = load_saved(ssid, pass) != 0;
    set_target(ssid);
    if (saved && apply_config(ssid, pass) == ESP_OK) {
        s.state = 1;
        esp_wifi_connect();
    } else
        s.state = 0;
    memset(pass, 0, sizeof(pass));
}

static void scan_now(void)
{
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    bool busy = s.scanning;
    s.scanning = true;
    s.want_scan = false;
    xSemaphoreGive(s.wlock);
    if (busy) {
        return;
    }
    esp_timer_stop(s.retry);
    const wifi_scan_config_t sc = {.show_hidden = false};
    esp_err_t err = esp_wifi_scan_start(&sc, false);
    if (err == ESP_ERR_WIFI_STATE && !s.associated) {
        /* the station is still trying to join: stop that until the scan ends */
        esp_wifi_disconnect();
        err = esp_wifi_scan_start(&sc, false);
    }
    if (err == ESP_OK) {
        return;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    s.scanning = false;
    bool again = ++s.scan_tries < SCAN_TRIES;
    if (again) {
        s.want_scan = true;
    } else {
        s.scan_tries = 0;
        s.scan_gen++;
    }
    xSemaphoreGive(s.wlock);
    ESP_LOGW(TAG, "scan did not start (%s)", esp_err_to_name(err));
    if (again) {
        kick(300);
    } else if (!s.associated && s.ssid[0]) {
        retry_in(200);
    }
}

/* esp_timer task: the Wi-Fi page's requests and the join's outcome. */
static void work_cb(void *arg)
{
    (void)arg;
    char ssid[33], pass[USBD_PASS_MAX + 1];
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    bool forget = s.want_forget, join = s.want_join, ok = s.joined_now;
    bool cancel = s.want_cancel, reconnect = s.want_reconnect;
    uint32_t epoch = s.request_epoch, active_epoch = s.active_epoch;
    uint8_t fail = s.fail_now;
    if (s.trying && !ok && !fail && esp_timer_get_time() >= s.try_until_us) {
        fail = fail_kind(s.last_reason);
    }
    s.want_forget = s.want_join = s.joined_now = s.want_cancel = s.want_reconnect = false;
    s.fail_now = PJF_NONE;
    memcpy(ssid, s.req_ssid, sizeof(ssid));
    memcpy(pass, s.req_pass, sizeof(pass));
    memset(s.req_pass, 0, sizeof(s.req_pass));
    xSemaphoreGive(s.wlock);
    if (forget) {
        forget_now(epoch);
    } else if (cancel) {
        cancel_now(epoch);
    } else if (reconnect) {
        if (load_saved(ssid, pass) && ssid[0])
            join_now(ssid, pass, epoch);
        else {
            xSemaphoreTake(s.wlock, portMAX_DELAY);
            if (epoch == s.request_epoch) {
                s.join = PJ_FAILED;
                s.join_fail = PJF_NOT_FOUND;
            }
            xSemaphoreGive(s.wlock);
        }
    } else if (join) {
        join_now(ssid, pass, epoch);
    } else if (ok) {
        joined(active_epoch);
    } else if (fail) {
        join_failed(fail, active_epoch);
    }
    memset(pass, 0, sizeof(pass));
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    bool scan = s.want_scan && !s.trying;
    xSemaphoreGive(s.wlock);
    if (scan) {
        scan_now();
    }
}

static void deadline_cb(void *arg)
{
    (void)arg;
    kick(0);
}

void usbd_net_scan(void)
{
    if (!s.wifi_up) {
        return;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    s.want_scan = true;
    s.scan_tries = 0;
    xSemaphoreGive(s.wlock);
    kick(0);
}

int usbd_net_list(usbd_ap_t *out, int max)
{
    if (!s.wlock || !out || max <= 0) {
        return 0;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    int n = s.n_aps < max ? s.n_aps : max;
    memcpy(out, s.aps, (size_t)n * sizeof(*out));
    xSemaphoreGive(s.wlock);
    return n;
}

void usbd_net_join(const char *ssid, const char *password)
{
    if (!s.wifi_up || !ssid || !password || !ssid[0] || strlen(ssid) > 32 || strlen(password) > USBD_PASS_MAX) {
        return;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    snprintf(s.req_ssid, sizeof(s.req_ssid), "%s", ssid);
    snprintf(s.req_pass, sizeof(s.req_pass), "%s", password);
    s.request_epoch++;
    s.trying = s.joined_now = false;
    s.fail_now = PJF_NONE;
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.want_join = true;
    s.want_forget = s.want_cancel = s.want_reconnect = false;
    s.join = PJ_TRYING;
    s.join_fail = PJF_NONE;
    s.join_gen++;
    snprintf(s.join_ssid, sizeof(s.join_ssid), "%s", ssid);
    xSemaphoreGive(s.wlock);
    kick(0);
}

void usbd_net_forget(void)
{
    if (!s.wifi_up) {
        return;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    s.want_forget = true;
    s.request_epoch++;
    s.trying = s.joined_now = false;
    s.fail_now = PJF_NONE;
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.want_join = false;
    s.want_cancel = s.want_reconnect = false;
    memset(s.req_pass, 0, sizeof(s.req_pass));
    xSemaphoreGive(s.wlock);
    kick(0);
}

void usbd_net_cancel(void)
{
    if (!s.wifi_up || !s.wlock)
        return;
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    if (!s.trying && !s.want_join && !s.want_reconnect && s.join != PJ_TRYING) {
        xSemaphoreGive(s.wlock);
        return;
    }
    s.want_cancel = true;
    s.request_epoch++;
    s.trying = false;
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.want_join = s.want_reconnect = s.joined_now = false;
    s.join = PJ_IDLE;
    s.join_gen++;
    s.fail_now = s.join_fail = PJF_NONE;
    memset(s.req_pass, 0, sizeof(s.req_pass));
    xSemaphoreGive(s.wlock);
    kick(0);
}

void usbd_net_reconnect(void)
{
    if (!s.wifi_up || !s.wlock)
        return;
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    s.want_reconnect = true;
    s.request_epoch++;
    s.trying = s.joined_now = false;
    s.fail_now = PJF_NONE;
    memset(s.try_pass, 0, sizeof(s.try_pass));
    s.want_join = s.want_cancel = s.want_forget = false;
    s.join = PJ_TRYING;
    s.join_fail = PJF_NONE;
    s.join_gen++;
    snprintf(s.join_ssid, sizeof(s.join_ssid), "%s", s.ssid);
    xSemaphoreGive(s.wlock);
    kick(0);
}

esp_err_t usbd_net_start_with_config(const usbd_net_config_t *cfg)
{
    if (cfg) {
        if (cfg->nvs_namespace && cfg->nvs_namespace[0]) {
            if (strlen(cfg->nvs_namespace) >= sizeof(s.nvs_ns)) {
                return ESP_ERR_INVALID_ARG;
            }
            snprintf(s.nvs_ns, sizeof(s.nvs_ns), "%s", cfg->nvs_namespace);
        }
        if (cfg->mdns_prefix && cfg->mdns_prefix[0]) {
            snprintf(s.mdns_prefix, sizeof(s.mdns_prefix), "%s", cfg->mdns_prefix);
        }
        if (cfg->sntp_server && cfg->sntp_server[0]) {
            snprintf(s.sntp_server, sizeof(s.sntp_server), "%s", cfg->sntp_server);
        }
        if (cfg->tz && cfg->tz[0]) {
            snprintf(s.tz, sizeof(s.tz), "%s", cfg->tz);
        }
        if (cfg->stop_port) {
            s.stop_port = cfg->stop_port;
        }
        if (cfg->stop_payload && cfg->stop_payload[0]) {
            snprintf(s.stop_payload, sizeof(s.stop_payload), "%s", cfg->stop_payload);
        }
    }
    s.lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s.lock, ESP_ERR_NO_MEM, TAG, "lock");
#if USBD_NET_HAS_USBX
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        usbx_net_set_mac(mac);
    }
    usbx_net_set_io(bridge_tx, bridge_release, NULL);
    const esp_timer_create_args_t hargs = {.callback = handover_cb, .name = "net_handover"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&hargs, &s.handover), TAG, "timer");
    const esp_timer_create_args_t sargs = {.callback = sample_cb, .name = "net_sample"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&sargs, &s.sample), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_timer_start_periodic(s.sample, 1000 * 1000), TAG, "timer");
#endif
    s.wlock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s.wlock, ESP_ERR_NO_MEM, TAG, "lock");
    const esp_timer_create_args_t wargs = {.callback = work_cb, .name = "wifi_work"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&wargs, &s.work), TAG, "timer");
    const esp_timer_create_args_t dargs = {.callback = deadline_cb, .name = "wifi_join"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&dargs, &s.deadline), TAG, "timer");

    char ssid[33], pass[USBD_PASS_MAX + 1];
    int from = load_saved(ssid, pass);
    set_target(ssid);
    s.state = from ? 2 : 0; /* until the driver is up */
    esp_err_t err = esp_netif_init();
    if (err == ESP_OK) {
        err = esp_event_loop_create_default();
        if (err == ESP_ERR_INVALID_STATE) {
            err = ESP_OK;
        }
    }
    if (err == ESP_OK) {
        s.sta = esp_netif_create_default_wifi_sta();
        if (!s.sta) err = ESP_ERR_NO_MEM;
    }
    if (err == ESP_OK) {
        const esp_timer_create_args_t targs = {.callback = retry_cb, .name = "wifi_retry"};
        err = esp_timer_create(&targs, &s.retry);
    }
    if (err == ESP_OK) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        err = esp_wifi_init(&cfg);
    }
    if (err == ESP_OK) {
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, on_connected, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (err == ESP_OK) {
        /* Modem sleep delays every reply to the next beacon, so a screenshot
         * (about 117 round trips) outlasts the Gateway's 60 s request window.
         * PORT runs on the PC's USB power. */
        esp_err_t ps_err = esp_wifi_set_ps(WIFI_PS_NONE);
        if (ps_err != ESP_OK) {
            ESP_LOGW(TAG, "modem sleep stays on (%s)", esp_err_to_name(ps_err));
        }
        if (from) {
            err = apply_config(ssid, pass);
        }
    }
    memset(pass, 0, sizeof(pass));
    ESP_RETURN_ON_ERROR(err, TAG, "wifi setup");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
#if USBD_NET_HAS_USBX
    esp_wifi_set_tx_done_cb(tx_done);
#endif
    s.wifi_up = true;
    if (from) {
        s.state = 1;
        ESP_LOGI(TAG, "joining %s (saved %s)", ssid, from == 1 ? active_nvs_ns() : "in Vibe Mode");
    } else {
        ESP_LOGW(TAG, "no Wi-Fi saved; pick one in SETTINGS > Wi-Fi");
    }
    return ESP_OK;
}

esp_err_t usbd_net_start(void)
{
    return usbd_net_start_with_config(NULL);
}

bool usbd_net_connected(void)
{
    return s.connected;
}

int usbd_net_state(void)
{
    return s.state;
}

void usbd_net_ip(char *out, int cap)
{
    if (!out || cap <= 0) {
        return;
    }
    char ip_buf[16];
    portENTER_CRITICAL(&s.mux);
    if (s.connected) {
        memcpy(ip_buf, s.ip, sizeof(ip_buf));
    } else {
        ip_buf[0] = 0;
    }
    portEXIT_CRITICAL(&s.mux);
    snprintf(out, (size_t)cap, "%s", ip_buf);
}

void usbd_net_ssid(char *out, int cap)
{
    if (!out || cap <= 0) {
        return;
    }
    if (!s.wlock) {
        snprintf(out, (size_t)cap, "%s", "");
        return;
    }
    xSemaphoreTake(s.wlock, portMAX_DELAY);
    snprintf(out, (size_t)cap, "%s", s.ssid);
    xSemaphoreGive(s.wlock);
}

int8_t usbd_net_rssi(void)
{
    wifi_ap_record_t ap;
    return s.associated && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

void usbd_net_clock(char *out, int cap)
{
    if (!out || cap <= 0) {
        return;
    }
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year + 1900 < 2025 || strftime(out, (size_t)cap, "%H:%M", &t) == 0) {
        snprintf(out, (size_t)cap, "%s", "");
    }
}

uint8_t usbd_net_channel(void)
{
    wifi_ap_record_t ap;
    return s.associated && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.primary : 0;
}
