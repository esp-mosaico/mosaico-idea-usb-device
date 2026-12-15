// SPDX-License-Identifier: Apache-2.0
// CAMERA pictures for PORT's two UVC streams: CAM 1 is the camera module in
// the left slot (a "no camera module" card while none is fitted), CAM 2 the
// sign picked on the CAMERA page.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "usbd_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t usbd_cam_init(usbd_sign_t sign);
/* App selection survives USB pause; idle reserves live until module removal. */
void usbd_cam_selected(bool selected);
/* UI thread, every tick: draws a camera's picture when the PC is reading it
 * and the picture has changed. */
void usbd_cam_ui_tick(usbd_app_t *app, uint32_t now_ms);
usbd_sign_t usbd_cam_sign(void);
void usbd_cam_set_sign(usbd_sign_t sign);
/* The DRAW strokes changed. */
void usbd_cam_sign_changed(void);
/* A camera board answers in the left slot. */
bool usbd_cam_module(void);
/* UI requests are atomic mailboxes; the capture task owns hardware changes. */
void usbd_cam_control(usbd_camera_control_t control, int value);
void usbd_cam_snapshot(usbd_snapshot_t *out);
/* Copies CAM 1's halftone cells while the camera board streams. */
bool usbd_cam_live_cells(uint8_t out[USBD_CAM_ROWS][USBD_CAM_COLS]);
/* UI owner thread: paint a consistent real-color RGB565 camera snapshot into
 * r, clipped to g->clip. Returns false until a fresh real frame is available.
 * Nonblocking; two 320x240 planes share one 307200-byte PSRAM allocation for
 * the application's lifetime. No live stage or USB JPEG buffer is borrowed. */
bool usbd_cam_paint_preview(pg_t *g, prect_t r);
/* A pinned local preview encoded at VGA for development screenshots. */
esp_err_t usbd_cam_peek_jpeg(uint8_t *out, size_t cap, size_t *size);
/* Diagnostic A/B only: true blocks capture on the identical preview processor;
 * false selects asynchronous preview. Applied only between mailbox jobs. */
void usbd_cam_preview_inline(bool enabled);
/* Development comparison: 0=compact preview/10fps while host captures,
 * 1=scalar inline, 2=scalar async, 3=preview paused, 4=in-place,
 * 5=old tiled/5fps, 6=PPA verify, 7=compact/5fps, 8=compact/8fps.
 * Analysis retains its full factory stage and5fps host budget. Not persisted. */
void usbd_cam_preview_mode(unsigned mode);
void usbd_cam_capture_buffers(unsigned count);
void usbd_cam_capture_clock(unsigned divider);
void usbd_cam_capture_phase(unsigned step);
void usbd_cam_capture_rate(unsigned fps);
void usbd_cam_capture_timing_request(void);
void usbd_cam_capture_recovery(bool enabled);
int usbd_cam_capture_recovery_diagnostics(char *out, size_t capacity);
/* Read-only JSON diagnostics; no sensor handle is borrowed by the caller. */
int usbd_cam_diagnostics(char *out, size_t capacity);
int usbd_cam_paint_diagnostics(char *out, size_t capacity);

#ifdef __cplusplus
}
#endif
