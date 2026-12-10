// SPDX-License-Identifier: Apache-2.0
// Wi-Fi station + CDC-NCM USB-WiFi L2 Ethernet bridge + mDNS + SNTP.
// Joins the network picked on the board (NVS namespace "port"), else falls back
// to Vibe Mode's saved credentials (read-only), and advertises _esp-iris._tcp.
//
// In NETWORK mode, the PC's USB CDC-NCM card takes the station MAC and raw L2
// frames are bridged between USB and Wi-Fi; the board steps its own IP stack
// aside on the first PC frame and reclaims it on mode exit, 3 s host absence,
// or UDP port 19773 "PORT STOP".
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "usbd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A PC on the shared link stops sharing with a UDP datagram "PORT STOP" to
 * this port (any address); it never leaves the board. */
#define USBD_NET_STOP_PORT 19773

typedef struct {
    const char *nvs_namespace; /* NVS namespace for saved Wi-Fi (1..15 chars, default "port") */
    const char *mdns_prefix;   /* mDNS hostname prefix "<prefix>-xxxx" (default "port") */
    const char *sntp_server;   /* SNTP server hostname (default "ntp.aliyun.com") */
    const char *tz;            /* POSIX TZ string (default "CST-8") */
    uint16_t stop_port;        /* UDP stop port when USB bridge is enabled (0 = 19773) */
    const char *stop_payload;  /* UDP stop payload (default "PORT STOP") */
} usbd_net_config_t;

/* Configurable entry point for reusable projects; NULL applies all defaults. */
esp_err_t usbd_net_start_with_config(const usbd_net_config_t *cfg);
esp_err_t usbd_net_start(void);
bool usbd_net_connected(void);
/* 0 no Wi-Fi saved, 1 joining, 2 offline (start failed) */
int usbd_net_state(void);

/* Non-blocking Wi-Fi management (worker task serialized with epoch guard). */
void usbd_net_scan(void);
int usbd_net_list(usbd_ap_t *out, int max);
void usbd_net_join(const char *ssid, const char *password);
void usbd_net_forget(void);
void usbd_net_cancel(void);
void usbd_net_reconnect(void);
/* Copies the dotted IPv4 address ("" when offline). */
void usbd_net_ip(char *out, int cap);
void usbd_net_ssid(char *out, int cap);
int8_t usbd_net_rssi(void);
uint8_t usbd_net_channel(void);
/* Local "HH:MM" once SNTP has set the clock, else "". */
void usbd_net_clock(char *out, int cap);

/* Offer the station to the USB network card (NETWORK mode) or give it back to
 * the board. Blocks briefly on the IP stack; not from the USB task. */
void usbd_net_share(bool on);
/* Called from the USB task when the PC asks to stop sharing; must not block. */
void usbd_net_set_stop_cb(void (*cb)(void *ctx), void *ctx);
/* NETWORK page facts: Wi-Fi, PC link and traffic. */
void usbd_net_snapshot(usbd_snapshot_t *out);

#ifdef __cplusplus
}
#endif
