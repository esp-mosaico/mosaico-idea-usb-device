// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Keys of the INPUT page (same order as usbd_key_t). */
typedef enum {
    USBX_KEY_COPY = 0,
    USBX_KEY_PASTE,
    USBX_KEY_UNDO,
    USBX_KEY_VOLDOWN,
    USBX_KEY_VOLUP,
    USBX_KEY_MUTE,
    USBX_KEY_PLAY,
    USBX_KEY_SHOT,
    USBX_KEY_LOCK,
    USBX_KEY_CUT,
    USBX_KEY_REDO,
    USBX_KEY_SELECTALL,
    USBX_KEY_SAVE,
    USBX_KEY_FIND,
    USBX_KEY_SWITCHAPP,
    USBX_KEY_ENTER,
    USBX_KEY_ESCAPE,
    USBX_KEY_BACKSPACE,
    USBX_KEY__COUNT,
} usbx_key_t;

/* Any task, not ISR. Reports are best effort in a bounded queue. Send only
 * while INPUT is linked; always pair presses with releases. mac selects the
 * platform shortcut map. Mouse buttons: bit 0 left, bit 1 right.
 */
void usbx_hid_mouse(int dx, int dy, int wheel, uint8_t buttons);
void usbx_hid_key(usbx_key_t key, bool mac, bool down);

#ifdef __cplusplus
}
#endif
