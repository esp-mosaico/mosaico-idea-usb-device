// SPDX-License-Identifier: Apache-2.0
// PORT app core: navigation, touch rules, mode switching, dirty regions.
// Touch rules follow the Vibe Mode 0.3 interaction contract:
//  * 10 ms haptic on a valid DOWN and on its UP, none on MOVE;
//  * moving more than 12 px cancels the tap for the rest of the contact;
//  * presses within 350 ms of a page change are ignored;
//  * back = back button, swipe right from the left 24 px, or AI short press;
//  * sheets close first and never let a tap fall through.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usbd_app_priv.h"
#include "usbd_help_data.h"
#include "usbd_vibe_wifi.h"

#define TAP_SLOP 12
#define SCROLL_STEP 14 /* px of two-finger travel per wheel step */
#define PAGE_GUARD_MS 350
#define EDGE_ZONE 24
#define EDGE_COMMIT 80
#define ANIM_MS 66
#define NET_MS 500
#define OPEN_AFTER_MS 2500
#define PASS_MIN 8
#define FLING_DECAY 0.004f /* per ms */

static const page_t k_mode_page[PM__COUNT] = {P_DISPLAY, P_AUDIO, P_CAMERA, P_INPUT, P_NETWORK, P_STORAGE};

static void invalidate(usbd_app_t *a, prect_t r)
{
    a->dirty = prect_union(a->dirty, prect_intersect(r, prect(0, 0, PG_W, PG_H)));
}

void usbd_app_invalidate(usbd_app_t *a)
{
    invalidate(a, prect(0, 0, PG_W, PG_H));
    ui_refresh_hits(a);
}

static void haptic(usbd_app_t *a)
{
    if (a->pf.haptic) {
        a->pf.haptic(a->pf.ctx);
    }
}

static void snapshot_now(usbd_app_t *a)
{
    if (a->pf.snapshot) {
        a->pf.snapshot(a->pf.ctx, &a->snap);
    }
}

static void camera_control(usbd_app_t *a, usbd_camera_control_t control, int value)
{
    if (!a->pf.camera_control)
        return;
    a->pf.camera_control(a->pf.ctx, control, value);
    snapshot_now(a);
    usbd_app_invalidate(a);
}

static void open_page(usbd_app_t *a, page_t p)
{
    page_t from = a->page;
    if (p >= P__COUNT)
        return;
    if (from != p) {
        if (p == P_HOME)
            a->depth = 0;
        else {
            int found = -1;
            for (int i = (int)a->depth - 1; i >= 0; i--)
                if (a->stack[i] == p) {
                    found = i;
                    break;
                }
            if (found >= 0)
                a->depth = (uint8_t)found;
            else if (a->depth < 16)
                a->stack[a->depth++] = from;
        }
    }
    bool old_wifi = from == P_WIFI || from == P_WIFIPW || from == P_WIFI_DETAIL;
    bool new_wifi = p == P_WIFI || p == P_WIFIPW || p == P_WIFI_DETAIL;
    if (old_wifi && !new_wifi)
        ui_vibe_wifi_leave(a);
    ui_input_drag_cancel(a);
    a->page = p;
    a->page_ms = a->now;
    a->sheet = SH_NONE;
    a->pending_mode = PM_NONE;
    a->pad_touch = false;
    a->trail_n = 0;
    a->scenario_ring = false;
    a->brightness_dragging = false;
    if (p == P_CAMERA && from != P_CAMERA && !a->camera_sign)
        camera_control(a, PCC_ANALYSIS, PCM_PREVIEW);
    if (p == P_DISPLAY && a->snap.display_streaming) {
        a->toast_until = a->now + 3000;
        a->toast_active = true;
    }
    if (p == P_WIFI || p == P_WIFIPW)
        ui_vibe_wifi_open(a);
    usbd_app_invalidate(a);
}
void ui_open_page(usbd_app_t *a, page_t p)
{
    open_page(a, p);
}
void ui_show_sheet(usbd_app_t *a, sheet_t kind)
{
    a->sheet = kind;
    usbd_app_invalidate(a);
}
void ui_vibe_wifi_request_forget(usbd_app_t *a)
{
    ui_show_sheet(a, SH_FORGET);
}
void ui_back(usbd_app_t *a)
{
    page_t p = a->depth ? a->stack[a->depth - 1] : P_HOME;
    if (p == a->page)
        p = P_HOME;
    open_page(a, p);
}
static void go_back(usbd_app_t *a)
{
    if (a->pending_mode != PM_NONE)
        return;
    if (a->sheet != SH_NONE) {
        a->sheet = SH_NONE;
        ui_vibe_wifi_invalidate(a);
        usbd_app_invalidate(a);
        return;
    }
    if (ui_input_back(a))
        return;
    if (a->page == P_HELP) {
        if (a->help_outcome) {
            a->help_outcome = false;
            usbd_app_invalidate(a);
            return;
        }
        if (a->help_step) {
            a->help_step--;
            usbd_app_invalidate(a);
            return;
        }
    }
    if (ui_vibe_wifi_back(a))
        return;
    if (a->page != P_HOME)
        ui_back(a);
}

static void start_switch(usbd_app_t *a, usbd_mode_t m)
{
    if (a->pf.usb_switch) {
        a->pf.usb_switch(a->pf.ctx, m);
    }
    if (a->pf.snapshot) {
        a->pf.snapshot(a->pf.ctx, &a->snap);
    }
    a->pending_mode = m;
    a->pending_ms = a->now;
    usbd_app_invalidate(a);
}

static void lane(usbd_app_t *a, usbd_mode_t m)
{
    /* USB callbacks may start a stream after the last UI tick. Decide at the
     * release that activates the lane, before interrupting the host. */
    snapshot_now(a);
    const usbd_snapshot_t *s = &a->snap;
    if (!(s->ready_mask & (1u << m))) {
        return;
    }
    if (s->link != PL_OFF && s->mode == m) {
        if (s->link != PL_LINKING) {
            open_page(a, k_mode_page[m]);
        }
        return;
    }
    if (ui_mode_busy(s)) {
        a->sheet = SH_SWITCH;
        a->sheet_target = m;
        usbd_app_invalidate(a);
        return;
    }
    start_switch(a, m);
}

static void stroke_undo(usbd_app_t *a)
{
    while (a->npts > 0) {
        a->npts--;
        if (a->pts[a->npts].x < 0) {
            break;
        }
    }
}

static void help_start(usbd_app_t *a, int topic)
{
    if (topic < 0 || topic > 5)
        return;
    if (a->page != P_HELP)
        a->help_origin = a->page;
    a->help_topic = (uint8_t)topic;
    a->help_step = 0;
    a->help_outcome = false;
    open_page(a, P_HELP);
}
static void help_finish(usbd_app_t *a)
{
    page_t p = a->help_origin < P__COUNT ? a->help_origin : P_SUPPORT;
    open_page(a, p);
}
static void help_link(usbd_app_t *a)
{
    const usbd_help_topic_t *topic = &usbd_help_topics[a->help_topic < 6 ? a->help_topic : 0];
    if (a->help_outcome) {
        open_page(a, P_ABOUT);
        return;
    }
    if (a->help_step == 0 && a->snap.link == PL_OFF) {
        start_switch(a, topic->mode >= 0 ? (usbd_mode_t)topic->mode : a->last_active_mode);
        return;
    }
    if (a->help_step == 0 && topic->mode >= 0 && (a->snap.mode != topic->mode || a->snap.link == PL_OFF)) {
        lane(a, (usbd_mode_t)topic->mode);
        return;
    }
    const char *action = topic->steps[a->help_step < 3 ? a->help_step : 0].action;
    if (!strcmp(action, "device"))
        open_page(a, P_ABOUT);
    else if (!strcmp(action, "wifi")) {
        a->wifi_return = P_HELP;
        open_page(a, P_WIFI);
    } else if (!strcmp(action, "display-guide"))
        ui_show_sheet(a, SH_DISPLAY_GUIDE);
    else if (!strcmp(action, "input-layout"))
        ui_show_sheet(a, SH_INPUT_OS);
    else if (!strcmp(action, "audio-details"))
        ui_show_sheet(a, SH_AUDIO_DETAILS);
    else if (!strcmp(action, "usb-guide"))
        help_start(a, 0);
    else if (!strcmp(action, "resume-usb"))
        start_switch(a, a->last_active_mode);
    else if (strstr(action, "-controls") && topic->mode >= 0)
        lane(a, (usbd_mode_t)topic->mode);
}

static void activate(usbd_app_t *a, action_t act)
{
    const usbd_snapshot_t *s = &a->snap;
    if (ui_input_action(a, (uint16_t)act))
        return;
    switch (act) {
    case A_BACK:
        go_back(a);
        break;
    case A_GEAR:
        open_page(a, P_SETTINGS);
        break;
    case A_ABOUT:
        open_page(a, P_ABOUT);
        break;
    case A_SUPPORT:
        open_page(a, P_SUPPORT);
        break;
    case A_STATUS_HELP:
        help_start(a, 0);
        break;
    case A_HELP:
        help_start(a, a->page == P_DISPLAY   ? 1
                      : a->page == P_CAMERA  ? 2
                      : a->page == P_AUDIO   ? 3
                      : a->page == P_INPUT   ? 4
                      : a->page == P_NETWORK ? 5
                                             : 0);
        break;
    case A_INPUT_HELP:
        a->sheet = SH_NONE;
        help_start(a, 4);
        break;
    case A_HELP_NEXT:
        if (a->help_step < 2)
            a->help_step++;
        else
            a->help_outcome = true;
        usbd_app_invalidate(a);
        break;
    case A_HELP_FINISH:
        help_finish(a);
        break;
    case A_HELP_OTHER:
        open_page(a, P_SUPPORT);
        break;
    case A_HELP_LINK:
        help_link(a);
        break;
    case A_DISPLAY_GUIDE:
        ui_show_sheet(a, SH_DISPLAY_GUIDE);
        break;
    case A_RATE_DETAILS:
        ui_show_sheet(a, SH_TRAFFIC);
        break;
    case A_GUIDE_MAC:
    case A_GUIDE_WIN:
        a->guide_win = act == A_GUIDE_WIN;
        usbd_app_invalidate(a);
        break;
    case A_CAM_REAL:
    case A_CAM_SIGN:
        if (a->camera_sign != (act == A_CAM_SIGN)) {
            a->camera_sign = act == A_CAM_SIGN;
            a->camera_tab_ms = a->now;
            a->camera_tab_anim = true;
            if (!a->camera_sign)
                camera_control(a, PCC_ANALYSIS, PCM_PREVIEW);
            usbd_app_invalidate(a);
        }
        break;
    case A_CAM_MORE:
        ui_show_sheet(a, SH_CAMERA_MORE);
        break;
    case A_CAM_MOTION:
    case A_CAM_RED:
    case A_CAM_GREEN:
    case A_CAM_BLUE: {
        snapshot_now(a);
        if (a->page != P_CAMERA || a->camera_sign || a->sheet != SH_CAMERA_MORE || !a->snap.cam_module || a->snap.camera_error) {
            usbd_app_invalidate(a);
            break;
        }
        int mode = (int)act - A_CAM_MOTION + PCM_MOTION;
        camera_control(a, PCC_ANALYSIS, a->snap.camera_analysis_mode == mode ? PCM_PREVIEW : mode);
        break;
    }
    case A_CAM_FLIP:
    case A_CAM_FLASH:
        snapshot_now(a);
        if (a->page == P_CAMERA && !a->camera_sign && a->sheet == SH_CAMERA_MORE && a->snap.cam_module &&
            !a->snap.camera_error)
            camera_control(a, act == A_CAM_FLIP ? PCC_FLIP : PCC_FLASH,
                           act == A_CAM_FLIP ? !a->snap.camera_flip : !a->snap.camera_flash);
        else
            usbd_app_invalidate(a);
        break;
    case A_SCRIM:
    case A_SH_CANCEL:
        a->sheet = SH_NONE;
        ui_vibe_wifi_invalidate(a);
        usbd_app_invalidate(a);
        break;
    case A_SH_OK:
        /* Refresh at release: the host can lock media after the sheet opens. */
        snapshot_now(a);
        if ((a->sheet == SH_SWITCH || a->sheet == SH_USBOFF || a->sheet == SH_VIBE) &&
            ui_storage_locked(&a->snap)) {
            usbd_app_invalidate(a);
            break;
        }
        if (a->sheet == SH_SWITCH) {
            a->sheet = SH_NONE;
            start_switch(a, a->sheet_target);
        } else if (a->sheet == SH_VIBE) {
            a->sheet = SH_NONE;
            if (a->pf.enter_vibe) {
                a->pf.enter_vibe(a->pf.ctx);
            }
            usbd_app_invalidate(a);
        } else if (a->sheet == SH_DISCARD_KEYS) {
            a->sheet = SH_NONE;
            ui_input_discard(a);
        } else if (a->sheet == SH_CLEAR) {
            a->sheet = SH_NONE;
            a->npts = 0;
            if (a->pf.sign_changed)
                a->pf.sign_changed(a->pf.ctx);
            usbd_app_invalidate(a);
        } else if (a->sheet == SH_FORGET) {
            a->sheet = SH_NONE;
            ui_vibe_wifi_confirm_forget(a);
            ui_vibe_wifi_invalidate(a);
            usbd_app_invalidate(a);
        } else {
            a->sheet = SH_NONE;
            if (a->pf.usb_switch) {
                a->pf.usb_switch(a->pf.ctx, PM_NONE);
            }
            usbd_app_invalidate(a);
        }
        break;
    case A_MIC:
        if (a->pf.set_mute) {
            a->pf.set_mute(a->pf.ctx, true, !s->mic_muted);
        }
        break;
    case A_SPK:
        if (a->pf.set_mute) {
            a->pf.set_mute(a->pf.ctx, false, !s->spk_muted);
        }
        break;
    case A_CLEAR:
        if (a->npts)
            ui_show_sheet(a, SH_CLEAR);
        break;
    case A_UNDO:
        stroke_undo(a);
        if (a->pf.sign_changed) {
            a->pf.sign_changed(a->pf.ctx);
        }
        usbd_app_invalidate(a);
        break;
    case A_INK:
        a->ink_orange = !a->ink_orange;
        usbd_app_invalidate(a);
        break;
    case A_DONE:
        open_page(a, P_CAMERA);
        break;
    case A_TAB_PAD:
    case A_TAB_KEYS:
        ui_input_set_tab(a, act == A_TAB_KEYS);
        break;
    case A_OS:
        ui_show_sheet(a, SH_INPUT_OS);
        break;
    case A_BT:
        if (a->pf.set_bt) {
            a->pf.set_bt(a->pf.ctx, !s->bt_on);
        }
        break;
    case A_WIFI:
        a->wifi_return = a->page;
        open_page(a, P_WIFI);
        break;
    case A_RESCAN:
        if (a->page == P_WIFI_DETAIL)
            ui_vibe_wifi_reconnect(a);
        else if (a->pf.wifi_scan)
            a->pf.wifi_scan(a->pf.ctx);
        break;
    case A_FORGET:
        ui_vibe_wifi_request_forget(a);
        break;
    case A_LANG_ROW:
        open_page(a, P_LANGUAGE);
        break;
    case A_LANG_EN:
    case A_LANG_ZH: {
        usbd_lang_t l = act == A_LANG_ZH ? USBD_LANG_ZH : USBD_LANG_EN;
        if (l != a->lang) {
            a->lang = l;
            if (a->pf.save_lang) {
                a->pf.save_lang(a->pf.ctx, l);
            }
            usbd_app_invalidate(a);
        }
        break;
    }
    case A_BRI_MINUS:
    case A_BRI_PLUS: {
        int v = s->brightness + (act == A_BRI_PLUS ? 5 : -5);
        v = v < 10 ? 10 : v > 100 ? 100 : v;
        if (a->pf.set_brightness) {
            a->pf.set_brightness(a->pf.ctx, (uint8_t)v);
        }
        break;
    }
    case A_VIBE:
        snapshot_now(a);
        a->sheet = SH_VIBE;
        usbd_app_invalidate(a);
        break;
    case A_USBOFF:
        snapshot_now(a);
        if (s->link == PL_OFF) {
            start_switch(a, a->last_active_mode);
        } else {
            a->sheet = SH_USBOFF;
            usbd_app_invalidate(a);
        }
        break;
    case A_STORAGE_RECONNECT:
        snapshot_now(a);
        if (s->mode == PM_STORAGE && s->storage_ejected && !ui_storage_locked(s))
            start_switch(a, PM_STORAGE);
        break;
    default:
        if (act >= A_LANE0 && act <= A_LANE5) {
            lane(a, (usbd_mode_t)(act - A_LANE0));
        } else if (act >= A_SIGN0 && act <= A_SIGN3) {
            if (a->pf.set_sign) {
                a->pf.set_sign(a->pf.ctx, (usbd_sign_t)(act - A_SIGN0));
            }
            if (act - A_SIGN0 == PSIGN_DRAW) {
                open_page(a, P_DRAW);
            }
        } else if (act >= A_HELP_TOPIC0 && act <= A_HELP_TOPIC5) {
            help_start(a, act - A_HELP_TOPIC0);
        }
        break;
    }
}

static const hit_t *hit_at(const usbd_app_t *a, int x, int y)
{
    for (int i = a->nhits - 1; i >= 0; i--) {
        const hit_t *h = &a->hits[i];
        if (prect_hits(h->r, x, y)) {
            float r = fminf(h->radius, fminf(h->r.w, h->r.h) * .5f);
            float px = x + .5f, py = y + .5f, cx = fmaxf(h->r.x + r, fminf(px, h->r.x + h->r.w - r)),
                  cy = fmaxf(h->r.y + r, fminf(py, h->r.y + h->r.h - r));
            if (r <= 0 || (px - cx) * (px - cx) + (py - cy) * (py - cy) <= r * r)
                return h;
        }
    }
    return NULL;
}

static prect_t hit_rect(const usbd_app_t *a, uint16_t act)
{
    for (int i = 0; i < a->nhits; i++) {
        if (a->hits[i].act == act) {
            return a->hits[i].r;
        }
    }
    return prect(0, 0, 0, 0);
}

/* What a press repaints: the target, plus the preview bubble of a key. */
static prect_t press_rect(const usbd_app_t *a, uint16_t act)
{
    prect_t key = hit_rect(a, act);
    if (act < A_KBD + 33 || act > A_KBD_LAST)
        return key;
    int bx = key.x + key.w / 2 - 31;
    bx = bx < 8 ? 8 : bx > 410 ? 410 : bx;
    return prect_union(key, prect(bx, key.y - 78, 62, 72));
}

static bool edge_back_allowed(const usbd_app_t *a)
{
    /* Full-surface pages hand the whole panel to the PC or the pen. */
    return a->sheet == SH_NONE && a->page != P_HOME && a->page != P_INPUT && a->page != P_DRAW &&
           !(a->page == P_DISPLAY && a->snap.display_streaming);
}

/* ---- surfaces ------------------------------------------------------------ */
static void draw_point(usbd_app_t *a, int x, int y, bool start)
{
    if (a->npts + 2 >= MAX_POINTS) {
        return;
    }
    int sx = (x - 32) * 640 / 416, sy = (y - 80) * 480 / 312;
    sx = sx < 0 ? 0 : sx > 639 ? 639 : sx;
    sy = sy < 0 ? 0 : sy > 479 ? 479 : sy;
    if (start) {
        a->pts[a->npts++] = (spoint_t){-1, (int16_t)(a->ink_orange ? 1 : 0)};
    }
    a->pts[a->npts++] = (spoint_t){(int16_t)sx, (int16_t)sy};
    invalidate(a, prect(x - 12, y - 12, 24, 24));
    if (a->npts > 1 && a->pts[a->npts - 2].x >= 0) {
        int px = 32 + a->pts[a->npts - 2].x * 416 / 640, py = 80 + a->pts[a->npts - 2].y * 312 / 480;
        int x0 = px < x ? px : x, y0 = py < y ? py : y;
        invalidate(a, prect(x0 - 12, y0 - 12, abs(px - x) + 24, abs(py - y) + 24));
    }
}

static uint8_t fingers(usbd_app_t *a)
{
    return a->pf.touch_fingers ? a->pf.touch_fingers(a->pf.ctx) : 1;
}

static void pad_move(usbd_app_t *a, int x, int y, bool start)
{
    uint8_t f = fingers(a);
    if (start) {
        a->pad_travel = 0;
        a->trail_n = 0;
        a->pad_scroll = 0;
        a->pad_max_fingers = f;
    } else if (f != a->pad_fingers) {
        /* The reported point may now belong to the other finger: re-anchor
         * instead of jumping the cursor. */
        if (f > a->pad_max_fingers) {
            a->pad_max_fingers = f;
        }
        a->pad_scroll = 0;
        if (a->pad_dragging && a->pf.hid_mouse) {
            a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 0);
            a->pad_dragging = false;
        }
    } else {
        int dx = x - a->pad_last_x, dy = y - a->pad_last_y;
        a->pad_travel += abs(dx) + abs(dy);
        if (f >= 2) {
            /* Content follows the fingers: macOS flips the wheel itself under
             * natural scrolling, Windows does not. */
            a->pad_scroll = (int16_t)(a->pad_scroll + (a->os_win ? dy : -dy));
            int steps = a->pad_scroll / SCROLL_STEP;
            if (steps && a->pf.hid_mouse) {
                a->pf.hid_mouse(a->pf.ctx, 0, 0, steps, 0);
            }
            a->pad_scroll = (int16_t)(a->pad_scroll - steps * SCROLL_STEP);
        } else if ((dx || dy) && a->pf.hid_mouse) {
            a->pf.hid_mouse(a->pf.ctx, dx * 2, dy * 2, 0, a->pad_dragging ? 1 : 0);
        }
        if (a->trail_n == TRAIL) {
            memmove(a->trail_x, a->trail_x + 1, sizeof(a->trail_x[0]) * (TRAIL - 1));
            memmove(a->trail_y, a->trail_y + 1, sizeof(a->trail_y[0]) * (TRAIL - 1));
            a->trail_n--;
        }
        a->trail_x[a->trail_n] = (int16_t)a->pad_last_x;
        a->trail_y[a->trail_n] = (int16_t)a->pad_last_y;
        a->trail_n++;
    }
    a->pad_fingers = f;
    a->pad_last_x = (int16_t)x;
    a->pad_last_y = (int16_t)y;
    invalidate(a, prect(24, 80, 432, 264));
}

static void hid_hold(usbd_app_t *a, uint16_t act, bool down)
{
    if (act >= A_KEY0 && act <= A_KEY8) {
        if (down) {
            a->held_action = ui_input_slot_key(a, act - A_KEY0);
            a->held_mac = !a->os_win;
        }
        if (a->held_action < PK__COUNT && a->pf.hid_key) {
            a->pf.hid_key(a->pf.ctx, a->held_action, a->held_mac, down);
            if (down)
                ui_input_sent(a, a->held_action);
        }
    } else if ((act == A_LEFT || act == A_RIGHT) && a->pf.hid_mouse)
        a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, down ? (act == A_LEFT ? 1 : 2) : 0);
}
static void brightness_move(usbd_app_t *a, int x)
{
    int v = 10 + (x - 113) * 90 / 254;
    v = v < 10 ? 10 : v > 100 ? 100 : v;
    a->brightness_preview = (uint8_t)(((v + 2) / 5) * 5);
    a->brightness_dragging = true;
    invalidate(a, prect(24, 250, 432, 126));
}
/* ---- pointer ------------------------------------------------------------- */
static bool pc_screen(const usbd_app_t *a)
{
    return a->page == P_DISPLAY && a->sheet == SH_NONE && a->snap.mode == PM_DISPLAY && a->snap.link == PL_LINKED &&
           a->snap.display_streaming;
}

/* A contact that lands on the live PC screen stays the PC's until it lifts,
 * even if the stream ends meanwhile, so the PC never keeps a stuck touch. */
static bool pc_contact(usbd_app_t *a, int x, int y, bool pressed, uint32_t now)
{
    if (pressed && !a->down) {
        if (!pc_screen(a) || !a->pf.display_touch) {
            return false;
        }
        a->down = a->to_pc = true;
        a->pressed = a->held_key = A_NONE;
        a->ignore = now - a->page_ms < PAGE_GUARD_MS;
        a->x0 = a->x = (int16_t)x;
        a->y0 = a->y = (int16_t)y;
        a->down_ms = now;
    } else if (!a->to_pc) {
        return false;
    } else if (!pressed) {
        a->down = a->to_pc = false;
    }
    if (!a->ignore) {
        a->pf.display_touch(a->pf.ctx, x, y, pressed);
    }
    return true;
}

void usbd_app_pointer(usbd_app_t *a, int x, int y, bool pressed, uint32_t now)
{
    a->now = now;
    if (a->pending_mode != PM_NONE)
        return;
    if (ui_vibe_wifi_pointer(a, x, y, pressed, now))
        return;
    if (pc_contact(a, x, y, pressed, now)) {
        return;
    }
    if (pressed && !a->down) {
        ui_refresh_hits(a);
        a->down = true;
        a->x0 = a->x = (int16_t)x;
        a->y0 = a->y = (int16_t)y;
        a->down_ms = now;
        a->canceled = false;
        a->edge = false;
        a->pending_mode = PM_NONE;
        a->ignore = now - a->page_ms < PAGE_GUARD_MS;
        a->pressed = A_NONE;
        if (a->ignore) {
            return;
        }
        if (ui_input_drag_down(a, x, y)) {
            haptic(a);
            return;
        }
        const hit_t *h = hit_at(a, x, y);
        if (x <= EDGE_ZONE && edge_back_allowed(a)) {
            a->edge = true;
        }
        if (!h) {
            return;
        }
        a->pressed = h->act;
        if (h->kind != K_SCRIM) {
            haptic(a);
        }
        if (h->act == A_SURF_PAD) {
            a->pad_touch = true;
            pad_move(a, x, y, true);
        } else if (h->act == A_SURF_DRAW) {
            draw_point(a, x, y, true);
        } else if (h->act == A_BRI_SLIDER) {
            brightness_move(a, x);
        } else if ((h->act >= A_KEY0 && h->act <= A_KEY8) || h->act == A_LEFT || h->act == A_RIGHT) {
            a->held_key = h->act;
            hid_hold(a, h->act, true);
        }
        invalidate(a, press_rect(a, h->act));
        return;
    }
    if (!a->down) {
        return;
    }
    if (pressed) {
        a->x = (int16_t)x;
        a->y = (int16_t)y;
        if (a->ignore) {
            return;
        }
        if (ui_input_drag_move(a, x, y))
            return;
        if (a->pressed == A_BRI_SLIDER) {
            brightness_move(a, x);
            return;
        }
        if (a->pressed == A_SURF_PAD) {
            pad_move(a, x, y, false);
            return;
        }
        if (a->pressed == A_SURF_DRAW) {
            draw_point(a, x, y, false);
            return;
        }
        int dx = x - a->x0, dy = y - a->y0;
        if (!a->canceled && dx * dx + dy * dy > TAP_SLOP * TAP_SLOP) {
            a->canceled = true;
            if (a->pressed != A_NONE && a->held_key == A_NONE) {
                invalidate(a, press_rect(a, a->pressed));
                a->pressed = A_NONE;
            }
        }
        return;
    }
    /* release */
    a->down = false;
    if (ui_input_drag_up(a, x, y)) {
        haptic(a);
        return;
    }
    uint16_t act = a->pressed;
    a->pressed = A_NONE;
    if (a->ignore) {
        return;
    }
    if (a->held_key != A_NONE) {
        uint16_t k = a->held_key;
        a->held_key = A_NONE;
        hid_hold(a, k, false);
        haptic(a);
        invalidate(a, hit_rect(a, k));
        return;
    }
    if (act == A_BRI_SLIDER) {
        a->brightness_dragging = false;
        if (a->pf.set_brightness)
            a->pf.set_brightness(a->pf.ctx, a->brightness_preview);
        snapshot_now(a);
        usbd_app_invalidate(a);
        haptic(a);
        return;
    }
    if (act == A_SURF_PAD) {
        a->pad_touch = false;
        if (a->pad_dragging) {
            if (a->pf.hid_mouse)
                a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 0);
            a->pad_dragging = false;
            invalidate(a, prect(24, 80, 432, 264));
            return;
        }
        if (a->pad_travel < TAP_SLOP && now - a->down_ms < 300 && a->pf.hid_mouse) {
            a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, a->pad_max_fingers >= 2 ? 2 : 1);
            a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 0);
            haptic(a);
        }
        invalidate(a, prect(24, 80, 432, 264));
        return;
    }
    if (act == A_SURF_DRAW) {
        if (a->pf.sign_changed) {
            a->pf.sign_changed(a->pf.ctx);
        }
        return;
    }
    if (a->page == P_CAMERA && a->camera_sign && a->sheet == SH_NONE && !a->edge && a->x0 >= 24 && a->x0 < 456 && a->y0 >= 80 && a->y0 < 287 &&
        abs(x - a->x0) > 60 && abs(y - a->y0) < 70) {
        int sign = (a->snap.sign + (x < a->x0 ? 1 : PSIGN__COUNT - 1)) % PSIGN__COUNT;
        if (a->pf.set_sign) {
            a->pf.set_sign(a->pf.ctx, (usbd_sign_t)sign);
        }
        a->snap.sign = (usbd_sign_t)sign;
        usbd_app_invalidate(a);
        return;
    }
    if (a->edge && x - a->x0 >= EDGE_COMMIT) {
        go_back(a);
        return;
    }
    const hit_t *released = hit_at(a, x, y);
    if (act != A_NONE && !a->canceled && released && released->act == act) {
        invalidate(a, press_rect(a, act));
        if (act != A_SCRIM) {
            haptic(a);
        }
        activate(a, (action_t)act);
    }
}

void usbd_app_key_ai(usbd_app_t *a, uint32_t now)
{
    a->now = now;
    if (a->pending_mode != PM_NONE)
        return;
    if (a->down) {
        uint16_t prev_pressed = a->pressed;
        if (a->held_key != A_NONE) {
            hid_hold(a, a->held_key, false);
            a->held_key = A_NONE;
        }
        if (a->pad_dragging && a->pf.hid_mouse)
            a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 0);
        if (a->to_pc && !a->ignore && a->pf.display_touch)
            a->pf.display_touch(a->pf.ctx, a->x, a->y, false);
        a->down = a->to_pc = a->pad_touch = a->pad_dragging = false;
        a->pressed = A_NONE;
        ui_input_drag_cancel(a);
        if (prev_pressed != A_NONE)
            invalidate(a, press_rect(a, prev_pressed));
    }
    if (a->sheet != SH_NONE || a->page != P_HOME) {
        haptic(a);
        go_back(a);
    }
}

/* As with a contact, a press that went to the PC is released there even if
 * the stream ends meanwhile. */
void usbd_app_key_boot(usbd_app_t *a, bool down, uint32_t now)
{
    a->now = now;
    if (!a->pf.display_right_button || down == a->boot_to_pc) {
        return;
    }
    if (down && !pc_screen(a)) {
        return;
    }
    a->boot_to_pc = down;
    a->pf.display_right_button(a->pf.ctx, down);
}

/* ---- time ------------------------------------------------------------------ */
static bool structural_change(const usbd_snapshot_t *x, const usbd_snapshot_t *y)
{
    usbd_snapshot_t p = *x, q = *y;
    usbd_snapshot_t *v[2] = {&p, &q};
    for (int i = 0; i < 2; i++) {
        memset(v[i]->bands, 0, sizeof(v[i]->bands));
        memset(v[i]->rx_hist, 0, sizeof(v[i]->rx_hist));
        memset(v[i]->tx_hist, 0, sizeof(v[i]->tx_hist));
        v[i]->rx_kbps = v[i]->tx_kbps = 0;
        v[i]->rx_bytes = v[i]->tx_bytes = 0;
        v[i]->storage_read_bytes = v[i]->storage_written_bytes = 0;
        v[i]->rssi = 0;
        v[i]->display_fps = 0;
        memset(v[i]->cam_fps, 0, sizeof(v[i]->cam_fps));
        memset(v[i]->cam_cells, 0, sizeof(v[i]->cam_cells));
        memset(v[i]->clock, 0, sizeof(v[i]->clock));
    }
    return memcmp(&p, &q, sizeof(p)) != 0;
}

bool usbd_app_tick(usbd_app_t *a, uint32_t now)
{
    uint32_t prev = a->now;
    a->now = now;
    if (a->pf.snapshot) {
        usbd_snapshot_t s = {0};
        a->pf.snapshot(a->pf.ctx, &s);
        if (structural_change(&s, &a->snap)) {
            bool live_before = a->snap.display_streaming;
            a->snap = s;
            if (a->page == P_DISPLAY && !live_before && s.display_streaming) {
                a->toast_until = now + 3000;
                a->toast_active = true;
            }
            usbd_app_invalidate(a);
        } else {
            a->snap = s;
        }
    }
    if (a->snap.mode >= 0 && a->snap.mode < PM__COUNT && a->snap.link != PL_OFF)
        a->last_active_mode = a->snap.mode;
    if (a->sheet == SH_NONE && ui_vibe_wifi_tick(a))
        invalidate(a, prect(0, 0, 480, 480));
    if (ui_input_tick(a, now))
        usbd_app_invalidate(a);
    if (a->down && a->pressed == A_SURF_PAD && !a->pad_dragging && a->pad_max_fingers == 1 &&
        a->pad_travel < TAP_SLOP && now - a->down_ms >= 500 && a->snap.link == PL_LINKED) {
        a->pad_dragging = true;
        if (a->pf.hid_mouse)
            a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 1);
        haptic(a);
    }
    if (a->snap.link != PL_LINKED || a->snap.mode != PM_INPUT) {
        if (a->held_key != A_NONE) {
            hid_hold(a, a->held_key, false);
            a->held_key = A_NONE;
        }
        if (a->pad_dragging) {
            if (a->pf.hid_mouse)
                a->pf.hid_mouse(a->pf.ctx, 0, 0, 0, 0);
            a->pad_dragging = false;
        }
    }
    if (a->pending_mode != PM_NONE && a->sheet == SH_NONE) {
        bool ready = a->snap.mode == a->pending_mode && (a->snap.link == PL_LINKED || a->snap.link == PL_NOHOST) &&
                     now - a->pending_ms > 300;
        if (ready || now - a->pending_ms > OPEN_AFTER_MS) {
            open_page(a, k_mode_page[a->pending_mode]);
        }
    }
    if (a->down && a->pressed == A_SURF_PAD) {
        /* A second finger that lands and lifts without moving the first sends
         * no pointer event; sample it so the tap still right-clicks. */
        uint8_t f = fingers(a);
        if (f > a->pad_max_fingers) {
            a->pad_max_fingers = f;
        }
    }
    if (!a->frozen) {
        uint32_t period = a->page == P_NETWORK || a->page == P_STORAGE ? NET_MS : ANIM_MS;
        /* Real PC frames repaint through the platform; only the test card animates. */
        bool pc_frames = false;
        if (a->page == P_DISPLAY && a->snap.display_streaming) {
            period = 33;
            a->pattern_t = now;
            pc_frames = a->pf.display_picture != NULL;
            if (a->toast_active && (int32_t)(now - a->toast_until) >= 0) {
                a->toast_active = false;
                invalidate(a, prect(100, 390, 280, 62));
            }
        }
        if (!pc_frames && now / period != prev / period) {
            invalidate(a, ui_anim_rect(a));
        }
        if (a->page == P_INPUT && !a->pad_touch && a->trail_n && now - a->down_ms > 300) {
            a->trail_n = 0;
            invalidate(a, prect(24, 80, 432, 264));
        }
    }
    return !prect_empty(a->dirty);
}

static void mask_corners(usbd_app_t *a, prect_t d)
{
    for (int y = d.y; y < d.y + d.h; y++) {
        if (y >= 60 && y < 420)
            continue;
        float dy = y < 60 ? 59.5f - y : y - 419.5f;
        int edge = (int)ceilf(60.f - sqrtf(fmaxf(0, 3600.f - dy * dy)) - .5f);
        for (int x = d.x; x < d.x + d.w; x++)
            if (x < edge || x >= 480 - edge)
                a->fb[(size_t)y * a->stride + x] = 0;
    }
}
prect_t usbd_app_render(usbd_app_t *a)
{
    prect_t d = a->dirty;
    if (prect_empty(d))
        return d;
    if (ui_vibe_wifi_active(a)) {
        if (a->sheet != SH_NONE)
            ui_vibe_wifi_invalidate(a);
        d = ui_vibe_wifi_render(a);
        if (a->sheet != SH_NONE) {
            d = prect(0, 0, 480, 480);
            pg_t g = {a->fb, a->stride, d};
            ui_t u = {a, &g};
            ui_draw_overlay(&u);
        }
    } else {
        pg_t g = {a->fb, a->stride, d};
        ui_t u = {a, &g};
        ui_draw_screen(&u);
    }
    if (!prect_empty(d))
        mask_corners(a, d);
    a->dirty = prect(0, 0, 0, 0);
    return d;
}

usbd_video_t usbd_app_video(const usbd_app_t *a)
{
    if (!pc_screen(a)) {
        return PV_UI;
    }
    return (a->toast_active && (int32_t)(a->now - a->toast_until) < 0) || a->frozen ? PV_OVERLAY : PV_FULL;
}

void usbd_app_render_sign(usbd_app_t *a, pg_t *g, prect_t r, uint32_t now)
{
    a->now = now;
    ui_sign(a, g, r, false);
}

void usbd_app_render_no_camera(usbd_app_t *a, pg_t *g, prect_t r)
{
    ui_no_camera(a, g, r);
}

/* ---- lifecycle --------------------------------------------------------------- */
usbd_app_t *usbd_app_create(const usbd_platform_t *pf, usbd_lang_t lang, uint16_t *fb, int stride)
{
    usbd_app_t *a = calloc(1, sizeof(*a));
    if (!a) {
        return NULL;
    }
    if (pf) {
        a->pf = *pf;
    }
    a->lang = lang;
    a->fb = fb;
    a->stride = stride;
    a->pending_mode = PM_NONE;
    a->sheet_target = PM_NONE;
    a->last_active_mode = PM_AUDIO;
    if (a->pf.snapshot) {
        a->pf.snapshot(a->pf.ctx, &a->snap);
    }
    if (a->snap.mode >= 0 && a->snap.mode < PM__COUNT)
        a->last_active_mode = a->snap.mode;
    ui_input_init(a);
    usbd_app_invalidate(a);
    return a;
}

void usbd_app_destroy(usbd_app_t *a)
{
    if (a) {
        ui_vibe_wifi_destroy(a);
    }
    free(a);
}

/* ---- host helpers -------------------------------------------------------- */
static const char *const k_page_names[P__COUNT] = {
    "home", "display",       "audio", "camera",  "draw", "input",      "network",    "settings",   "language",
    "wifi", "wifi-password", "about", "support", "help", "input-edit", "key-picker", "wifi-detail", "storage"};

const char *usbd_app_page_name(const usbd_app_t *a)
{
    return k_page_names[a->page];
}

int usbd_app_hit_list(const usbd_app_t *a, char *out, int cap)
{
    if (!a || !out || cap < 3) {
        if (out && cap > 0)
            out[0] = '\0';
        return 0;
    }
    if (ui_vibe_wifi_active(a) && a->sheet == SH_NONE)
        return ui_vibe_wifi_hit_list(a, out, cap);
    int n = 1;
    out[0] = '[';
    for (int i = 0; i < a->nhits; i++) {
        const hit_t *h = &a->hits[i];
        int avail = cap - n - 1;
        if (avail <= 1)
            break;
        int len = snprintf(out + n, (size_t)avail, "%s{\"act\":%u,\"kind\":%u,\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}",
                           i ? "," : "", h->act, h->kind, h->r.x, h->r.y, h->r.w, h->r.h);
        if (len < 0 || len >= avail)
            break;
        n += len;
    }
    out[n++] = ']';
    out[n] = '\0';
    return n;
}

static void add_poly(usbd_app_t *a, const int16_t (*p)[2], int n, bool orange)
{
    a->pts[a->npts++] = (spoint_t){-1, (int16_t)orange};
    for (int i = 0; i < n; i++) {
        a->pts[a->npts++] = (spoint_t){(int16_t)(p[i][0] * 640 / 448), (int16_t)(p[i][1] * 480 / 336)};
    }
}

static void seed_drawing(usbd_app_t *a)
{
    /* The design's "Hi!" + star, in canvas pixels. */
    static const int16_t h1[][2] = {{70, 230}, {72, 180}, {74, 140}, {78, 120}};
    static const int16_t h2[][2] = {{78, 175}, {100, 168}, {118, 166}, {132, 170}};
    static const int16_t h3[][2] = {{132, 118}, {130, 160}, {132, 200}, {134, 236}};
    static const int16_t i1[][2] = {{168, 168}, {168, 190}, {168, 214}, {170, 236}};
    static const int16_t i2[][2] = {{168, 132}, {169, 134}};
    static const int16_t e1[][2] = {{214, 110}, {212, 150}, {212, 180}, {214, 212}};
    static const int16_t e2[][2] = {{214, 236}, {215, 237}};
    static const int16_t ul[][2] = {{70, 272}, {150, 262}, {260, 262}, {330, 270}};
    static const int16_t st[][2] = {{330, 120}, {342, 146}, {370, 149}, {349, 167}, {356, 195}, {330, 180},
                                    {305, 195}, {312, 167}, {291, 149}, {319, 146}, {330, 120}};
    a->npts = 0;
    add_poly(a, h1, 4, false);
    add_poly(a, h2, 4, false);
    add_poly(a, h3, 4, false);
    add_poly(a, i1, 4, false);
    add_poly(a, i2, 2, false);
    add_poly(a, e1, 4, true);
    add_poly(a, e2, 2, true);
    add_poly(a, ul, 4, true);
    add_poly(a, st, 11, false);
}

bool usbd_app_scenario(usbd_app_t *a, const char *name, uint32_t now)
{
    static const struct {
        const char *name;
        page_t page;
    } map[] = {
        {"home", P_HOME},
        {"home-switching", P_HOME},
        {"home-nohost", P_HOME},
        {"sheet-switch", P_HOME},
        {"display-guide", P_DISPLAY},
        {"display-live", P_DISPLAY},
        {"audio", P_AUDIO},
        {"audio-muted", P_AUDIO},
        {"camera", P_CAMERA},
        {"camera-draw", P_DRAW},
        {"input-trackpad", P_INPUT},
        {"input-keys", P_INPUT},
        {"network", P_NETWORK},
        {"network-nowifi", P_NETWORK},
        {"settings", P_SETTINGS},
        {"language", P_LANGUAGE},
        {"wifi", P_WIFI},
        {"wifi-none", P_WIFI},
        {"wifi-password", P_WIFIPW},
        {"wifi-password-sym", P_WIFIPW},
        {"wifi-password-joining", P_WIFIPW},
    };
    int found = -1;
    for (int i = 0; i < (int)(sizeof(map) / sizeof(map[0])); i++) {
        if (strcmp(map[i].name, name) == 0) {
            found = i;
        }
    }
    if (found < 0) {
        return false;
    }
    a->now = now;
    if (a->pf.snapshot) {
        a->pf.snapshot(a->pf.ctx, &a->snap);
    }
    a->frozen = true;
    a->wifi_return = P_SETTINGS;
    open_page(a, map[found].page);
    a->page_ms = now - PAGE_GUARD_MS;
    a->tab_keys = strcmp(name, "input-keys") == 0;
    a->held_key = a->tab_keys ? A_KEY0 : A_NONE;
    a->os_win = false;
    a->ink_orange = false;
    if (strcmp(name, "sheet-switch") == 0) {
        a->sheet = SH_SWITCH;
        a->sheet_target = PM_CAMERA;
    }
    if (strcmp(name, "camera-draw") == 0 || strcmp(name, "camera") == 0) {
        seed_drawing(a);
    }
    if (strcmp(name, "input-trackpad") == 0) {
        a->scenario_ring = true;
        a->x = 300;
        a->y = 176;
        a->trail_n = TRAIL;
        for (int i = 0; i < TRAIL; i++) {
            a->trail_x[i] = (int16_t)(162 + 22 * i);
            a->trail_y[i] = (int16_t)(226 - 4 * i);
        }
    }
    if (map[found].page == P_WIFIPW) {
        bool sym = strcmp(name, "wifi-password-sym") == 0, joining = strcmp(name, "wifi-password-joining") == 0;
        snprintf(a->pw_ssid, sizeof(a->pw_ssid), "Studio-5G");
        a->pressed = sym || joining ? A_NONE : A_KBD + 'e';
    }
    usbd_app_invalidate(a);
    return true;
}
