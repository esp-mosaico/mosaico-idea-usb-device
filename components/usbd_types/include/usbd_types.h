// SPDX-License-Identifier: Apache-2.0
// Tier-0 shared value types for ESP-Mosaico PORT components.
// Zero ESP-IDF or UI dependencies; shared identically by device components
// (usbd_board, usbd_net, usbd_cam, usbd_ui) and the host UI simulator.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { USBD_LANG_EN = 0, USBD_LANG_ZH = 1 } usbd_lang_t;

typedef enum {
    PM_NONE = -1,
    PM_DISPLAY = 0,
    PM_AUDIO,
    PM_CAMERA,
    PM_INPUT,
    PM_NETWORK,
    PM_STORAGE = 5,
    PM__COUNT,
} usbd_mode_t;

typedef enum {
    PL_OFF = 0, /* detached from the bus (USB OFF) */
    PL_NOHOST,  /* attached, no PC has configured us */
    PL_LINKING, /* re-enumerating as a new identity */
    PL_LINKED,  /* PC configured the current identity */
} usbd_link_t;

typedef enum { PSIGN_CLOCK = 0, PSIGN_ONAIR, PSIGN_BRB, PSIGN_DRAW, PSIGN__COUNT } usbd_sign_t;

typedef enum {
    PCM_PREVIEW = 0,
    PCM_MOTION = 1,
    PCM_RED = 2,
    PCM_GREEN = 3,
    PCM_BLUE = 4,
} usbd_camera_mode_t;

typedef enum { PCC_ANALYSIS = 0, PCC_FLIP, PCC_FLASH } usbd_camera_control_t;

#define USBD_HIST 53
#define USBD_BANDS 24
#define USBD_APS 24 /* networks one Wi-Fi scan reports */
#define USBD_PASS_MAX 64
/* CAM 1 halftone preview grid */
#define USBD_CAM_COLS 34
#define USBD_CAM_ROWS 24

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open;
} usbd_ap_t;

/* The last network joined from the board's Wi-Fi page. */
typedef enum { PJ_IDLE = 0, PJ_TRYING, PJ_JOINED, PJ_FAILED } usbd_join_t;
typedef enum { PJF_NONE = 0, PJF_PASSWORD, PJF_NOT_FOUND, PJF_OTHER } usbd_join_fail_t;

typedef struct {
    usbd_mode_t mode;
    usbd_link_t link;
    uint8_t ready_mask; /* bit per usbd_mode_t this firmware implements */
    /* DISPLAY */
    bool display_streaming;
    uint16_t display_fps;
    /* AUDIO */
    bool audio_playing;
    bool mic_live; /* PC has opened the mic stream */
    bool mic_muted, spk_muted;
    uint8_t volume; /* 0..100, set by the PC */
    uint16_t rate_khz;
    uint8_t bands[USBD_BANDS]; /* 0..7 lit cells per column */
    /* CAMERA */
    bool cam_streaming[2];
    bool cam_module; /* camera module present in the left slot */
    uint8_t cam_fps[2];
    bool cam_live;                                   /* cam_cells hold the module's live picture */
    uint8_t cam_cells[USBD_CAM_ROWS][USBD_CAM_COLS]; /* CAM 1 brightness 0..255 */
    usbd_sign_t sign;
    char clock[6]; /* "HH:MM" for the CLOCK sign, "" if unknown */
    /* NETWORK */
    bool wifi_saved, wifi_connected, host_up, bt_on;
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    uint8_t wifi_gen; /* 4/5/6 for 802.11n/ac/ax, 0 if older or unknown */
    uint32_t rx_kbps, tx_kbps;
    uint64_t rx_bytes, tx_bytes;
    uint8_t rx_hist[USBD_HIST], tx_hist[USBD_HIST]; /* 0..6 and 0..3 cells */
    /* Wi-Fi page: scan_gen changes when a scan ends (read it with wifi_list);
     * join_gen counts wifi_join calls, join/join_fail describe the newest. */
    bool wifi_scanning;
    uint8_t scan_gen, join_gen;
    uint8_t join, join_fail; /* usbd_join_t, usbd_join_fail_t */
    char join_ssid[33];
    /* DEVICE */
    char device[20];
    char firmware[32];
    char dev_ip[16];
    uint8_t dev_link_state; /* when dev_ip is empty: 0 no Wi-Fi saved, 1 joining, 2 offline */
    uint8_t brightness;     /* 10..100 */
    /* Factory camera analysis status: ready, learning, scene changed, unavailable. */
    uint8_t camera_analysis_mode, camera_analysis_status, camera_regions;
    bool camera_error, camera_flip, camera_flash;
    /* STORAGE: 512-byte sectors; counters describe host USB transfers. */
    bool storage_ready, storage_ejected, storage_error, storage_prevent_removal;
    uint32_t storage_blocks, storage_read_bytes, storage_written_bytes;
} usbd_snapshot_t;

#ifdef __cplusplus
}
#endif
