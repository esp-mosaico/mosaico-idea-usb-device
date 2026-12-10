// SPDX-License-Identifier: Apache-2.0
// PORT UI core: portable C, shared by the device (GSP canvas) and the host
// preview. The UI reads a snapshot of the USB/radio state and asks the platform
// to act; it never calls TinyUSB, Wi-Fi or GSP directly.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "usbd_types.h"
#include "usbd_gfx.h"
#include "usbd_strings.h"
#include "usbd_input_prefs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PK_COPY = 0,
    PK_PASTE,
    PK_UNDO,
    PK_VOLDOWN,
    PK_VOLUP,
    PK_MUTE,
    PK_PLAY,
    PK_SHOT,
    PK_LOCK,
    PK_CUT,
    PK_REDO,
    PK_SELECTALL,
    PK_SAVE,
    PK_FIND,
    PK_SWITCHAPP,
    PK_ENTER,
    PK_ESCAPE,
    PK_BACKSPACE,
    PK__COUNT,
} usbd_key_t;

/* Platform services. Every callback is optional; ctx is passed back. Calls
 * come from the UI owner thread and must not block. */
typedef struct {
    void *ctx;
    void (*snapshot)(void *ctx, usbd_snapshot_t *out);
    void (*usb_switch)(void *ctx, usbd_mode_t mode); /* PM_NONE = USB off */
    void (*haptic)(void *ctx);                       /* 10 ms pulse */
    void (*set_brightness)(void *ctx, uint8_t percent);
    void (*save_lang)(void *ctx, usbd_lang_t lang);
    void (*set_mute)(void *ctx, bool mic, bool muted);
    void (*set_sign)(void *ctx, usbd_sign_t sign);
    void (*set_bt)(void *ctx, bool on);
    void (*hid_mouse)(void *ctx, int dx, int dy, int wheel, uint8_t buttons);
    void (*hid_key)(void *ctx, usbd_key_t key, bool mac, bool down);
    void (*sign_changed)(void *ctx);     /* drawing changed: refresh CAM 2 */
    void (*enter_vibe)(void *ctx);       /* reboot into Vibe Mode */
    uint8_t (*touch_fingers)(void *ctx); /* fingers down now; absent = 1 */
    /* DISPLAY live: paint the PC picture into g->clip (absent = test card) and
     * take touches and the right mouse button meant for the PC. */
    void (*display_picture)(void *ctx, pg_t *g);
    void (*display_touch)(void *ctx, int x, int y, bool down);
    void (*display_right_button)(void *ctx, bool down);
    /* Wi-Fi page. wifi_list copies the last scan, strongest first. A joined
     * network is saved on the board; password "" joins an open network. */
    void (*wifi_scan)(void *ctx);
    int (*wifi_list)(void *ctx, usbd_ap_t *out, int max);
    void (*wifi_join)(void *ctx, const char *ssid, const char *password);
    void (*wifi_forget)(void *ctx);
    /* Stable local camera picture; false means no current real frame. */
    bool (*camera_picture)(void *ctx, pg_t *g, prect_t area);
    void (*wifi_cancel)(void *ctx);
    void (*wifi_reconnect)(void *ctx);
    bool (*input_load)(void *ctx, usbd_input_prefs_t *out);
    bool (*input_save)(void *ctx, const usbd_input_prefs_t *prefs);
    void (*camera_control)(void *ctx, usbd_camera_control_t control, int value);
} usbd_platform_t;

typedef struct usbd_app usbd_app_t;

/* What the screen shows while DISPLAY is live: the UI, the PC picture with UI
 * on top (the back hint), or the PC picture alone (the platform may then show
 * PC frames without rendering the UI). */
typedef enum { PV_UI = 0, PV_OVERLAY, PV_FULL } usbd_video_t;

usbd_app_t *usbd_app_create(const usbd_platform_t *pf, usbd_lang_t lang, uint16_t *fb, int stride);
void usbd_app_destroy(usbd_app_t *app);
/* Advance time (ms, monotonic). Returns true when something must be redrawn. */
bool usbd_app_tick(usbd_app_t *app, uint32_t now_ms);
/* Pointer sample in screen pixels. */
void usbd_app_pointer(usbd_app_t *app, int x, int y, bool pressed, uint32_t now_ms);
/* Physical keys. */
void usbd_app_key_ai(usbd_app_t *app, uint32_t now_ms);
/* Boot key: the right mouse button while the PC picture is live. */
void usbd_app_key_boot(usbd_app_t *app, bool down, uint32_t now_ms);
/* Paint pending dirty regions into the framebuffer; returns their union. */
prect_t usbd_app_render(usbd_app_t *app);
void usbd_app_invalidate(usbd_app_t *app);
usbd_video_t usbd_app_video(const usbd_app_t *app);
/* Render the selected sign (CAM 2 picture) into any target rectangle. Text
 * signs are drawn in 206x146 preview units centred in r; DRAW scales to r. */
void usbd_app_render_sign(usbd_app_t *app, pg_t *g, prect_t r, uint32_t now_ms);
/* CAM 1 picture while no camera module is fitted, centred in r. */
void usbd_app_render_no_camera(usbd_app_t *app, pg_t *g, prect_t r);

/* Host/test helpers: jump to a design state ("home", "audio-muted", ...). */
bool usbd_app_scenario(usbd_app_t *app, const char *name, uint32_t now_ms);
const char *usbd_app_page_name(const usbd_app_t *app);
int usbd_app_hit_list(const usbd_app_t *app, char *out, int cap); /* JSON array */

/* ---- fake platform (Batch 1: sim and device until the USB core lands) ---- */
typedef struct usbd_fake usbd_fake_t;
usbd_fake_t *usbd_fake_create(void);
void usbd_fake_destroy(usbd_fake_t *fake);
void usbd_fake_platform(usbd_fake_t *fake, usbd_platform_t *out);
void usbd_fake_tick(usbd_fake_t *fake, uint32_t now_ms);
/* key=value overrides: host=0|1, mode=audio, playing=0|1, wifi=0|1, ... */
bool usbd_fake_set(usbd_fake_t *fake, const char *key, const char *value, uint32_t now_ms);
/* JSON counters of the platform calls the UI made (host checks). */
int usbd_fake_stats(usbd_fake_t *fake, char *out, int cap);
/* Model half of a design scenario (see usbd_app_scenario). */
bool usbd_fake_scenario(usbd_fake_t *fake, const char *name, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
