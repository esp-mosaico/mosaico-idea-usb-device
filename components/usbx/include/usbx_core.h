// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Same numbering as usbd_mode_t in the UI core. */
typedef enum {
    USBX_NONE = -1,
    USBX_DISPLAY = 0,
    USBX_AUDIO,
    USBX_CAMERA,
    USBX_INPUT,
    USBX_NETWORK,
    USBX_STORAGE,
    USBX__COUNT,
} usbx_mode_t;

/* Same numbering as usbd_link_t in the UI core. */
typedef enum { USBX_OFF = 0, USBX_NOHOST, USBX_LINKING, USBX_LINKED } usbx_link_t;

/* Snapshot dimensions shared with the audio and camera APIs. */
#define USBX_BANDS 24
#define USBX_CAMS 2

typedef struct {
    usbx_mode_t mode;
    usbx_link_t link;
    bool display_streaming; /* PC has sent a frame since it configured us */
    uint16_t display_fps;   /* frames received in the last second */
    bool playing;           /* PC is streaming to the speaker right now */
    bool mic_open;          /* PC has opened the microphone stream */
    uint8_t volume;         /* host volume 0..100 */
    bool host_muted;
    uint8_t bands[USBX_BANDS];             /* speaker spectrum, 0..7 lit cells */
    bool cam_streaming[USBX_CAMS];         /* PC is reading the camera's frames */
    uint8_t cam_fps[USBX_CAMS];            /* frames the PC took in the last second */
    bool net_host;                         /* PC has configured the network card */
    uint32_t net_to_pc, net_from_pc;       /* frame bytes so far, wrapping */
    uint32_t net_lost;                     /* frames for the PC dropped on a full queue */
    uint32_t net_deepest;                  /* most frames ever waiting for the PC */
    uint32_t net_frames, net_wait_us;      /* frames sent to the PC, their total time queued */
    uint32_t net_full;                     /* times frames waited with no room on USB */
    uint32_t net_in_xfers, net_in_busy_us; /* IN transfers to the PC, their total time on the bus */
    bool storage_ready, storage_ejected, storage_error, storage_prevent_removal;
    uint32_t storage_blocks, storage_read_bytes, storage_written_bytes;
} usbx_state_t;

/* Optional USB descriptor identity override; call before usbx_init() or while
 * detached. Any NULL argument or NULL product_names[mode] keeps the default
 * "ESP-Mosaico" strings. Passed pointers must remain valid for the lifetime of usbx. */
void usbx_set_identity(const char *manufacturer, const char *const product_names[USBX__COUNT]);

/* Starts the PHY and owner task, detached until the first switch. Call from
 * application startup. Repeated successful calls are no-ops; a concurrent init
 * returns ESP_ERR_INVALID_STATE. Failed setup is unwound for retry; if PHY
 * release itself fails, the port stays reserved until reset and init rejects
 * further attempts with ESP_ERR_INVALID_STATE.
 * There is no public runtime deinit: this component owns the port for its life.
 */
esp_err_t usbx_init(void);
/* Modes this firmware implements. USBX_NONE is valid only for usbx_switch. */
bool usbx_supported(usbx_mode_t mode);
/* Nonblocking task-context request. ESP_OK means queued, not enumerated.
 * Pending requests coalesce to the newest one. USBX_NONE detaches. A full
 * queue returns ESP_ERR_TIMEOUT without changing the requested mode.
 * A failed rebuild attempts one rollback; observe usbx_get_state for outcome.
 */
esp_err_t usbx_switch(usbx_mode_t mode);
/* Any task, not ISR. mode is the latest accepted request (or rollback result);
 * link describes USB progress. The class counters are observational snapshots.
 * NULL is ignored.
 */
void usbx_get_state(usbx_state_t *out);

#ifdef __cplusplus
}
#endif
