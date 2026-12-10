// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifndef PORT_USB_FULL_REINIT
#define PORT_USB_FULL_REINIT 1
#endif
#if PORT_USB_FULL_REINIT != 0 && PORT_USB_FULL_REINIT != 1
#error PORT_USB_FULL_REINIT must be 0 or 1
#endif

#if PORT_USB_FULL_REINIT
// External producers publish nonblocking work to a fixed application mailbox.
bool usbx_defer(void (*function)(void *), void *argument);

// Task-only lifecycle status; no steady packet instrumentation.
void port_dwc2_lifecycle_begin(void);
int port_dwc2_lifecycle_error(void);
bool port_dwc2_irq_attached(uint8_t rhport);
#else
#define usbx_defer(function, argument) (usbd_defer_func(function, argument, false), true)
#endif
