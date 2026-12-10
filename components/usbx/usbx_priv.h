// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "tusb.h"
#include "usbx.h"
#include "usbx_lifecycle.h"

/* Interface / endpoint layout per mode (each mode numbers from zero). */
enum { USBX_AUDIO_ITF_CTRL = 0, USBX_AUDIO_ITF_SPK, USBX_AUDIO_ITF_MIC, USBX_AUDIO_ITF_TOTAL };
#define USBX_AUDIO_EP_OUT 0x01
#define USBX_AUDIO_EP_IN 0x81
#define USBX_AUDIO_EP_FB 0x82

enum { USBX_INPUT_ITF_HID = 0, USBX_INPUT_ITF_TOTAL };
#define USBX_INPUT_EP_HID 0x81
enum { USBX_RID_KEYBOARD = 1, USBX_RID_MOUSE, USBX_RID_CONSUMER };

/* DISPLAY keeps the order of Espressif's USB extend-screen example, which the
 * Windows IDD driver binds to: vendor 0, touch HID 1, then the headset. */
enum {
    USBX_DISP_ITF_VENDOR = 0,
    USBX_DISP_ITF_HID,
    USBX_DISP_ITF_AUDIO,
    USBX_DISP_ITF_TOTAL = USBX_DISP_ITF_AUDIO + 3
};
#define USBX_DISP_EP_VENDOR 0x01
#define USBX_DISP_EP_HID 0x82
#define USBX_DISP_EP_AUDIO_OUT 0x03
#define USBX_DISP_EP_AUDIO_IN 0x83
#define USBX_DISP_EP_AUDIO_FB 0x84
enum { USBX_RID_TOUCH = 1, USBX_RID_TOUCH_MAX };
#define USBX_TOUCH_POINTS 5

/* CAMERA: each camera's control interface is followed by its own streaming
 * interface. TinyUSB's tud_video_n_frame_xfer indexes the endpoint buffer by
 * control instance, which only matches this one-to-one order. macOS lists one
 * camera per device (both get the same AVFoundation ID) and keeps the last
 * function, so the sign board (CAM 2) is function 1 and the live CAM 1 is 2. */
enum { USBX_CAM_ITF_VC1 = 0, USBX_CAM_ITF_VS1, USBX_CAM_ITF_VC2, USBX_CAM_ITF_VS2, USBX_CAM_ITF_TOTAL };
#define USBX_CAM_EP_1 0x81
#define USBX_CAM_EP_2 0x82

enum { USBX_NET_ITF_CTRL = 0, USBX_NET_ITF_DATA, USBX_NET_ITF_TOTAL };
#define USBX_NET_EP_NOTIF 0x81
#define USBX_NET_EP_OUT 0x02
#define USBX_NET_EP_IN 0x82

enum { USBX_STORAGE_ITF = 0, USBX_STORAGE_ITF_TOTAL };
#define USBX_STORAGE_EP_OUT 0x01
#define USBX_STORAGE_EP_IN 0x81

/* Mode whose descriptors the host is (re)enumerating; written only while the
 * device is detached, read by the descriptor callbacks in the USB task. */
extern volatile usbx_mode_t g_usbx_desc_mode;

/* usbx_desc.c */
void usbx_desc_init(void);
uint16_t usbx_desc_hid_report_len(void);
/* First headset interface (control) of the current mode. */
uint8_t usbx_desc_audio_itf(void);

/* usbx_audio.c (all called from the USB task unless noted) */
esp_err_t usbx_audio_init(void);
void usbx_audio_enable(bool on);
void usbx_audio_bus_reset(void); /* also called from the genuine reset IRQ hook */
void usbx_audio_suspend(bool suspended);
void usbx_audio_poll(void);
void usbx_audio_state(usbx_state_t *out);         /* any task */
void usbx_audio_local_mute(bool mic, bool muted); /* any task */

/* usbx_hid.c */
esp_err_t usbx_hid_init(void);
void usbx_hid_reset(void); /* USB owner task only */
void usbx_hid_bus_reset(void); /* gate only; safe from the genuine reset IRQ */
void usbx_hid_mount(void);
void usbx_hid_poll(void);

/* usbx_display.c (USB task unless noted) */
esp_err_t usbx_display_init(void);
void usbx_display_reset(void);
void usbx_display_poll(void);
void usbx_display_state(usbx_state_t *out); /* any task */

/* usbx_video.c (USB task unless noted) */
void usbx_video_reset(void);
void usbx_video_suspend(bool suspended);
void usbx_video_poll(void);
void usbx_video_state(usbx_state_t *out); /* any task */
void usbx_video_prepare(void);
void usbx_desc_camera_caps(const usbx_camera_caps_t *caps);

/* usbx_net.c (USB task unless noted) */
esp_err_t usbx_net_init(void);
void usbx_net_reset(void);
void usbx_net_poll(void);
void usbx_net_state(usbx_state_t *out, bool mounted); /* any task */
const char *usbx_net_mac_string(void);

/* usbx_storage.c: task-owned I/O, observational snapshot from any task. */
void usbx_storage_start(void);
void usbx_storage_stop(void);
void usbx_storage_state(usbx_state_t *out);
void usbx_storage_bus_reset(void); /* gate only; genuine reset IRQ or USB task */

/* Initialization rollback only, before the USB owner has been started. */
void usbx_hid_init_abort(void);
void usbx_audio_init_abort(void);
void usbx_display_init_abort(void);
void usbx_net_init_abort(void);
