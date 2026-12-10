// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NETWORK: a CDC-NCM network card. Frames from the PC go to rx in the USB
 * task; returning false means "busy, offer it again later". Frames for the PC
 * are queued from any task and copied out in the USB task; their token then
 * goes back through release, also when the frame is dropped. Rejected sends
 * may call release synchronously in the submitting task. Both callbacks must
 * be nonblocking; rx bytes are borrowed only until rx returns. */
typedef bool (*usbx_net_rx_t)(const uint8_t *frame, uint16_t len, void *ctx);
typedef void (*usbx_net_release_t)(void *token, void *ctx);
/* Configure after init and before NETWORK starts. Keep callbacks/context fixed
 * until NETWORK is detached and all tokens returned. release is required for
 * sending; rx may be NULL for a transmit-only application. */
void usbx_net_set_io(usbx_net_rx_t rx, usbx_net_release_t release, void *ctx);
/* Set after init and before selecting NETWORK. The PC card's Ethernet
 * address takes effect at the next enumeration; mac must be non-NULL. */
void usbx_net_set_mac(const uint8_t mac[6]);
void usbx_net_link(bool up);                                      /* any task */
/* frame must remain readable until release returns token. Each call is a
 * distinct loan, including when the same pointer is submitted again. */
void usbx_net_send(const void *frame, uint16_t len, void *token); /* any task */
/* rx has room again: a frame it turned away is offered now, not at the next
 * poll. */
void usbx_net_rx_room(void); /* any task */

#ifdef __cplusplus
}
#endif
