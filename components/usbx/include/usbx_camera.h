// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "usbx_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Two UVC Motion-JPEG cameras: 0 = camera module, 1 = Sign. */
#define USBX_CAMERA_W 640
#define USBX_CAMERA_H 480

typedef enum {
    USBX_CAMERA_SENSOR_NONE = 0,
    USBX_CAMERA_SENSOR_OV3640,
    USBX_CAMERA_SENSOR_SC101IOT,
} usbx_camera_sensor_t;
typedef struct {
    usbx_camera_sensor_t sensor;
    uint16_t width, height;
    uint32_t interval_100ns, max_frame_bytes;
} usbx_camera_caps_t;
typedef struct {
    uint16_t width, height;
    uint32_t interval_100ns, generation;
    uint8_t frame_index;
    bool committed;
    uint32_t commit_id; /* Advances only on a valid host COMMIT, never withdrawal. */
} usbx_camera_request_t;
/* Called by the USB worker while detached, after all real-camera loans are
 * returned. May wait boundedly for the camera worker; must not call USB APIs.
 */
typedef esp_err_t (*usbx_camera_prepare_t)(void *ctx, usbx_camera_caps_t *out);
/* Register before selecting CAMERA; keep callback/context alive until detached. */
void usbx_camera_set_prepare(usbx_camera_prepare_t prepare, void *ctx);
/* Force a detached capability refresh when CAMERA is the requested mode. */
esp_err_t usbx_camera_refresh(void);
/* Valid cameras return a snapshot even before COMMIT (committed=false). */
bool usbx_camera_get_request(int cam, usbx_camera_request_t *out);
/* Nonblocking: the USB worker cancels loans and advances generation.
 * A generation change is not a callback fence: wait for every done/producer
 * loan flag before freeing capture resources. */
void usbx_camera_withdraw(int cam);

/* CAMERA: the newest JPEG offered for a camera is sent at the PC's frame rate,
 * again and again until a newer one replaces it. The buffer stays usbx's until
 * the done callback hands it back
 * (from the USB task or from inside usbx_camera_offer; must not block). */
typedef void (*usbx_jpeg_done_t)(int cam, uint8_t *jpeg, void *ctx);
/* Register before the first offer. Do not replace it while any loan remains. */
void usbx_camera_set_done(usbx_jpeg_done_t done, void *ctx);
void usbx_camera_offer(int cam, uint8_t *jpeg, size_t size); /* any task */
/* cam must be in [0, USBX_CAMS); invalid cam/NULL jpeg does not transfer.
 * Register done first. For valid cam/non-NULL jpeg, ownership always transfers: rejected/stale
 * frames are returned through done too, possibly inside this call. A true
 * result means admitted, not consumed by the host. Mark a buffer loaned before
 * calling and never release it again based only on the return value. Source
 * bytes are never changed. Capacity may equal size; padding is generated in
 * the transfer layer. Reoffering an already-owned pointer does not add a loan.
 */
bool usbx_camera_offer_frame(int cam, const uint8_t *jpeg, size_t size, size_t capacity, uint32_t generation);
bool usbx_camera_streaming(int cam); /* any task */

#ifdef __cplusplus
}
#endif
