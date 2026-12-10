// SPDX-License-Identifier: Apache-2.0
// Internal state of the PORT UI. Pages are drawn and hit-tested by the same
// functions (ui_t.g == NULL means "collect hits only"), so a control's drawing
// and its touch target can never drift apart.
#pragma once

#include "usbd_ui.h"
#include "usbd_input.h"

/* Shared PORT palette. */
#define C_BLACK 0x0B0D0C
#define C_INK 0xF4F3ED
#define C_SEC 0xC4C8BF
#define C_DIM 0x92988F
#define C_FAINT 0x6A6C74
#define C_BRAND 0xFF7040
#define C_LANE_BG 0x171A17
#define C_LANE_BORDER 0x2A2E29
#define C_RULE 0x2E2F30
#define C_LANE_ON_BG 0x2A2019
#define C_LANE_ON_BORDER 0xFF7040
#define C_STEP_BG 0x141415
#define C_DEMO_BORDER 0x454548
#define C_DOT_OFF 0x1F2023
#define C_PAD_BG 0x0E0E0F
#define C_PAD_DOT 0x26272A
#define C_OUTLINE 0x4A4B50
#define C_BACK_BG 0x1B1E1A

typedef enum {
    P_HOME = 0,
    P_DISPLAY,
    P_AUDIO,
    P_CAMERA,
    P_DRAW,
    P_INPUT,
    P_NETWORK,
    P_SETTINGS,
    P_LANGUAGE,
    P_WIFI,
    P_WIFIPW,
    P_ABOUT,
    P_SUPPORT,
    P_HELP,
    P_KEY_EDIT,
    P_KEY_PICK,
    P_WIFI_DETAIL,
    P_STORAGE,
    P__COUNT,
} page_t;

/* Keyboard key codes besides printable ASCII (A_KBD + code). */
enum { KC_SHIFT = 1, KC_MODE = 2, KC_DEL = 8, KC_GO = 13 };

typedef enum {
    SH_NONE = 0,
    SH_SWITCH,
    SH_USBOFF,
    SH_VIBE,
    SH_DISCARD_KEYS,
    SH_CLEAR,
    SH_INPUT_OS,
    SH_AUDIO_DETAILS,
    SH_TRAFFIC,
    SH_DISPLAY_GUIDE,
    SH_FORGET,
    SH_CAMERA_MORE,
} sheet_t;

typedef enum {
    A_NONE = 0,
    A_SCRIM,
    A_BACK,
    A_GEAR,
    A_UNDO,
    A_LANE0,
    A_LANE1,
    A_LANE2,
    A_LANE3,
    A_LANE4,
    A_LANE5,
    A_SH_CANCEL,
    A_SH_OK,
    A_MIC,
    A_SPK,
    A_SIGN0,
    A_SIGN1,
    A_SIGN2,
    A_SIGN3,
    A_CLEAR,
    A_INK,
    A_DONE,
    A_TAB_PAD,
    A_TAB_KEYS,
    A_OS,
    A_LEFT,
    A_RIGHT,
    A_KEY0,
    A_KEY8 = A_KEY0 + 8,
    A_BT,
    A_LANG_ROW,
    A_BRI_MINUS,
    A_BRI_PLUS,
    A_USBOFF,
    A_VIBE,
    A_LANG_EN,
    A_LANG_ZH,
    A_SURF_PAD,
    A_SURF_DRAW,
    A_WIFI,
    A_RESCAN,
    A_FORGET,
    A_EYE,
    A_AP0,
    A_AP_LAST = A_AP0 + USBD_APS - 1,
    A_KBD,
    A_KBD_LAST = A_KBD + 126,
    A_STATUS_HELP,
    A_HELP,
    A_ABOUT,
    A_SUPPORT,
    A_CAM_REAL,
    A_CAM_SIGN,
    A_DISPLAY_GUIDE,
    A_RATE_DETAILS,
    A_HELP_TOPIC0,
    A_HELP_TOPIC5 = A_HELP_TOPIC0 + 5,
    A_HELP_NEXT,
    A_HELP_FINISH,
    A_HELP_LINK,
    A_HELP_OTHER,
    A_INPUT_HELP,
    A_GUIDE_MAC,
    A_GUIDE_WIN,
    A_BRI_SLIDER,
    A_CAM_MORE,
    A_CAM_MOTION,
    A_CAM_RED,
    A_CAM_GREEN,
    A_CAM_BLUE,
    A_CAM_FLIP,
    A_CAM_FLASH,
    A_STORAGE_RECONNECT,
} action_t;

typedef enum { K_HEADER = 0, K_BUTTON, K_PRIMARY, K_LANE, K_SURFACE, K_KEY, K_SCRIM, K_KBD } hit_kind_t;

typedef struct {
    prect_t r;
    float radius;
    uint8_t kind;
    uint16_t act;
} hit_t;

#define MAX_HITS 48
#define MAX_POINTS 1600
#define TRAIL 6

typedef struct {
    int16_t x, y; /* sign space 640x480; x == -1 starts a new stroke */
} spoint_t;

struct usbd_app {
    usbd_platform_t pf;
    usbd_snapshot_t snap;
    usbd_lang_t lang;
    uint16_t *fb;
    int stride;
    prect_t dirty;

    page_t page;
    sheet_t sheet;
    usbd_mode_t sheet_target;
    uint32_t now, page_ms;
    bool frozen; /* scenario: stop animations for simulator captures */

    /* pending open after a mode switch */
    usbd_mode_t pending_mode;
    uint32_t pending_ms;
    usbd_mode_t last_active_mode;
    page_t stack[16];
    uint8_t depth;
    void *vibe_wifi;
    uint8_t help_topic, help_step;
    bool help_outcome, guide_win;
    page_t help_origin;
    bool camera_sign;
    bool brightness_dragging;
    uint8_t brightness_preview;
    uint32_t camera_tab_ms;
    bool camera_tab_anim;
    uint32_t touch_feedback_until;
    int16_t touch_feedback_x, touch_feedback_y;

    /* contact */
    bool down, ignore, canceled, edge;
    bool to_pc;      /* this contact belongs to the PC screen */
    bool boot_to_pc; /* the Boot key's press went to the PC as the right button */
    int16_t x0, y0, x, y;
    uint16_t pressed;  /* action under the finger */
    uint16_t held_key; /* key / L / R held for HID */
    usbd_key_t held_action;
    bool held_mac, pad_dragging;
    uint32_t down_ms;

    /* INPUT */
    bool tab_keys, os_win;
    bool pad_touch;
    int16_t trail_x[TRAIL], trail_y[TRAIL];
    uint8_t trail_n;
    int16_t pad_last_x, pad_last_y;
    int32_t pad_travel;
    uint8_t pad_fingers, pad_max_fingers;
    int16_t pad_scroll; /* vertical travel not yet sent as wheel steps */
    bool scenario_ring;
    usbd_input_state_t input;

    /* DRAW */
    spoint_t pts[MAX_POINTS];
    uint16_t npts;
    bool ink_orange;
    uint16_t stroke_start;

    /* DISPLAY */
    bool was_streaming;
    bool toast_active;
    uint32_t toast_until;
    uint32_t pattern_t;

    /* Wi-Fi navigation; list and keyboard state belong to usbd_vibe_wifi.c. */
    page_t wifi_return; /* page that opened the Wi-Fi page */
    char pw_ssid[33];

    /* hit list of the current screen */
    hit_t hits[MAX_HITS];
    int nhits;
};

typedef struct {
    usbd_app_t *a;
    pg_t *g; /* NULL: hit collection pass */
} ui_t;

/* Page rendering and input helpers. */
void ui_draw_screen(ui_t *u);
void ui_draw_overlay(ui_t *u);
void ui_page_input(ui_t *u);
void ui_page_key_edit(ui_t *u);
void ui_page_key_pick(ui_t *u);
void ui_open_page(usbd_app_t *a, page_t page);
void ui_back(usbd_app_t *a);
void ui_show_sheet(usbd_app_t *a, sheet_t kind);
void ui_vibe_wifi_request_forget(usbd_app_t *a);
static inline void ui_invalidate(usbd_app_t *a)
{
    usbd_app_invalidate(a);
}
void ui_refresh_hits(usbd_app_t *a);
bool ui_mode_busy(const usbd_snapshot_t *s);
bool ui_storage_locked(const usbd_snapshot_t *s);
bool ui_storage_active(const usbd_snapshot_t *s);
prect_t ui_anim_rect(usbd_app_t *a); /* region that animates on this page */
void ui_sign(usbd_app_t *a, pg_t *g, prect_t r, bool preview);
void ui_no_camera(usbd_app_t *a, pg_t *g, prect_t r);
void ui_pc_picture(ui_t *u);
void ui_draw_strokes(usbd_app_t *a, pg_t *g, prect_t r);

static inline const char *S(const usbd_app_t *a, ps_id_t id)
{
    return ps_get(a->lang, id);
}
