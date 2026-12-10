// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define USBX_DISPLAY_W 480
#define USBX_DISPLAY_H 480

/* DISPLAY: newest complete PC frame (USBX_DISPLAY_W x USBX_DISPLAY_H RGB565,
 * native byte order, cache written back), or NULL. The caller owns it until
 * usbx_display_release; frames received meanwhile replace any untaken one.
 * Any task, not ISR. */
uint16_t *usbx_display_take(void);
/* Return each taken/accepted frame exactly once, including after mode switch.
 * NULL is allowed; foreign pointers and double releases are not. */
void usbx_display_release(uint16_t *frame);
/* Optional: offered each complete frame first, in the USB task; returning
 * true takes ownership, false leaves it for usbx_display_take. Must not block.
 */
typedef bool (*usbx_frame_sink_t)(uint16_t *frame, void *ctx);
/* Configure before DISPLAY starts. Keep context alive across in-flight calls;
 * unregistering does not wait for a callback already running. */
void usbx_display_set_sink(usbx_frame_sink_t sink, void *ctx);
/* DISPLAY: one-finger touch on the panel, sent to the PC as a touchscreen. */
void usbx_display_touch(int x, int y, bool down);
/* DISPLAY: the right mouse button. Only a mirror tool reads it (the HID
 * touchscreen has no buttons); dropped until one has asked for touches. */
void usbx_display_right_button(bool down);

#ifdef __cplusplus
}
#endif
