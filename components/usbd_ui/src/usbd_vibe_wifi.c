// SPDX-License-Identifier: Apache-2.0
// Wi-Fi page controller only. Vibe's original VUI renderer, resource bundle,
// list, scrolling, native keyboard and key-preview logic are linked unchanged.
#include "usbd_app_priv.h"
#include "usbd_vibe_wifi.h"
#include "usbd_vibe_render.h"
#include "usbd_icons.h"
#include "factory_network_credentials.h"
#include "vui_ids.h"
#include "vui_input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

enum { CURRENT_CARD_HIT = 60000, WIFI_POLL_MS = 120, FRAME_MS = 33, TAP_TOLERANCE = 12 };

typedef struct {
    usbd_app_t *app;
    vui_handle_t ui;
    vui_list_t list;
    usbd_ap_t aps[USBD_APS];
    unsigned count;
    uint8_t scan_gen, join_watch, failure;
    bool list_loaded, owned_join, reconnecting, short_password, last_connected;
    bool shown, contact, current_card, edge_contact, force, entered;
    bool target_valid, blocked, go_ready, have_release;
    char selected[33], password[USBD_PASS_MAX + 1], captured_ssid[33], last_ssid[33];
    int x0, y0, release_x, release_y;
    uint32_t clock, next_poll, next_frame, release_ms;
    uint16_t *scratch;
} wifi_view_t;

static wifi_view_t *view(const usbd_app_t *a)
{
    return a ? (wifi_view_t *)a->vibe_wifi : NULL;
}

static const char *tr(const wifi_view_t *w, const char *zh, const char *en)
{
    return w->app->lang == USBD_LANG_ZH ? zh : en;
}

static void secret_clear(char *text, size_t size)
{
    volatile char *p = text;
    while (size--) {
        *p++ = 0;
    }
}

static uint16_t color(unsigned rgb)
{
    return (uint16_t)(((rgb >> 19) << 11) | (((rgb >> 10) & 63) << 5) | ((rgb >> 3) & 31));
}

static void haptic(wifi_view_t *w)
{
    if (w->app->pf.haptic) {
        w->app->pf.haptic(w->app->pf.ctx);
    }
}

static void set_text(wifi_view_t *w, uint16_t id, const char *text)
{
    (void)vui_set_text(w->ui, id, text);
}

static void sync_snapshot(wifi_view_t *w)
{
    if (w->app->pf.snapshot) {
        w->app->pf.snapshot(w->app->pf.ctx, &w->app->snap);
    }
}

static void keyboard_reset(wifi_view_t *w)
{
    (void)vui_component_set_visible(w->ui, VUI_VIBE_OBJ_KEY_PASSWORD_KEYBOARD_LOWER, true);
    (void)vui_component_set_visible(w->ui, VUI_VIBE_OBJ_KEY_PASSWORD_KEYBOARD_UPPER, false);
    (void)vui_component_set_visible(w->ui, VUI_VIBE_OBJ_KEY_PASSWORD_KEYBOARD_SYM, false);
    (void)vui_component_set_visible(w->ui, VUI_VIBE_OBJ_KEY_PASSWORD_KEYBOARD_SYM2, false);
}

static void show(wifi_view_t *w, bool password)
{
    usbd_app_t *a = w->app;
    a->page = password ? P_WIFIPW : P_WIFI;
    a->page_ms = a->now;
    a->down = a->ignore = a->canceled = false;
    a->pressed = A_NONE;
    w->contact = w->target_valid = w->current_card = w->blocked = false;
    if (!password) {
        secret_clear(w->password, sizeof(w->password));
        w->shown = false;
        set_text(w, VUI_VIBE_BIND_PASSWORD_DISPLAY, tr(w, "输入密码", "Enter password"));
        (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_EYE_ON_VISIBLE, false);
        (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_EYE_OFF_VISIBLE, true);
    }
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_HOME_VISIBLE, false);
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_WIFI_VISIBLE, !password);
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_VISIBLE, password);
    w->force = true;
    ui_invalidate(a);
}

static void pull_networks(wifi_view_t *w)
{
    usbd_app_t *a = w->app;
    usbd_ap_t aps[USBD_APS] = {0};
    int count = a->pf.wifi_list ? a->pf.wifi_list(a->pf.ctx, aps, USBD_APS) : 0;
    count = count < 0 ? 0 : count > USBD_APS ? USBD_APS : count;
    unsigned n = 0;
    for (int i = 0; i < count; ++i) {
        if (a->snap.wifi_connected && !strcmp(aps[i].ssid, a->snap.ssid)) {
            continue;
        }
        w->aps[n++] = aps[i];
    }
    w->count = n;
    w->scan_gen = a->snap.scan_gen;
    w->last_connected = a->snap.wifi_connected;
    snprintf(w->last_ssid, sizeof(w->last_ssid), "%s", a->snap.ssid);
    vui_err_t result = vui_list_set_total(w->ui, w->list, n);
    if (result == VUI_OK)
        result = vui_list_refresh(w->ui, w->list);
    w->list_loaded = result == VUI_OK;
}

static vui_err_t network_row(vui_handle_t ui, vui_row_t row, uint32_t index, void *ctx)
{
    wifi_view_t *w = ctx;
    if (index >= w->count) {
        return VUI_ERR_INVALID_ARG;
    }
    char detail[80];
    const usbd_ap_t *ap = &w->aps[index];
    snprintf(detail, sizeof(detail), "%s · %d dBm",
             tr(w, ap->open ? "开放" : "加密", ap->open ? "Open network" : "Secured"), ap->rssi);
    vui_err_t err = vui_vibe_networks_row_row_set_networks_title_text(ui, row, ap->ssid);
    if (err == VUI_OK) {
        err = vui_vibe_networks_row_row_set_networks_detail_text(ui, row, detail);
    }
    return err;
}

static void project_password(wifi_view_t *w)
{
    const size_t n = strlen(w->password);
    const bool ready = n >= 8 && factory_network_password_valid(w->password);
    if (ready != w->go_ready) {
        w->go_ready = ready;
        w->force = true;
    }
    char projection[USBD_PASS_MAX + 1] = {0};
    if (w->shown) {
        memcpy(projection, w->password, n);
    } else {
        memset(projection, '*', n);
    }
    set_text(w, VUI_VIBE_BIND_SSID, w->selected);
    set_text(w, VUI_VIBE_BIND_PASSWORD_DISPLAY,
             n ? projection + (n > 22 ? n - 22 : 0) : tr(w, "输入密码", "Enter password"));
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_EYE_ON_VISIBLE, w->shown);
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_EYE_OFF_VISIBLE, !w->shown);
    const char *note;
    if (w->owned_join) {
        note = tr(w, "正在连接…", "Connecting...");
    } else if (w->failure == PJF_PASSWORD) {
        note = tr(w, "请检查密码后重试", "Check password and try again");
    } else if (w->failure) {
        note = tr(w, "连接失败", "Connection failed");
    } else {
        note = tr(w, "密码 · 8-63 / 64 HEX", "Use 8-63 bytes or 64 hex digits");
    }
    set_text(w, VUI_VIBE_BIND_PASSWORD_ERROR, note);
    (void)vui_set_color(w->ui, VUI_VIBE_BIND_PASSWORD_ERROR,
                        color(w->failure || w->short_password ? 0xff8a85
                              : w->owned_join                 ? 0xff6439
                                                              : 0xb2b7ba));
    secret_clear(projection, sizeof(projection));
}

static void project_wifi(wifi_view_t *w)
{
    const usbd_snapshot_t *s = &w->app->snap;
    char detail[80], section[80];
    const bool trying = w->owned_join || (!s->wifi_connected && s->dev_link_state == 1);
    const char *ssid = w->owned_join ? w->selected : s->ssid;
    set_text(w, VUI_VIBE_BIND_HEADING_15, "Wi-Fi");
    set_text(w, VUI_VIBE_BIND_WIFI_CONNECTION,
             ssid[0] && (s->wifi_saved || trying) ? ssid : tr(w, "未连接", "Not connected"));
    if (w->owned_join) {
        snprintf(detail, sizeof(detail), "%s", tr(w, "正在连接…", "Connecting..."));
    } else if (s->wifi_connected) {
        snprintf(detail, sizeof(detail), "%s%s%s", tr(w, "已连接", "Connected"),
                 s->dev_ip[0] ? " · "
                 : s->host_up ? " · USB · DHCP"
                              : "",
                 s->dev_ip);
    } else {
        snprintf(detail, sizeof(detail), "%s",
                 tr(w, trying ? "正在连接…" : "请选择下方网络", trying ? "Connecting..." : "Choose a network below"));
    }
    set_text(w, VUI_VIBE_BIND_WIFI_DETAIL, detail);
    /* The approved PORT layout keeps Forget in the full-size details page.
     * Both names refer to the original Vibe button/text node. Hide it through
     * VUI's public bindings; the original resource bundle remains unchanged. */
    set_text(w, VUI_VIBE_BIND_STATIC_521, "");
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_BUTTON_FORGET_VISIBLE, false);
    if (s->wifi_scanning) {
        snprintf(section, sizeof(section), "%s", tr(w, "正在扫描…", "Scanning..."));
    } else {
        snprintf(section, sizeof(section), "%s · %u", tr(w, "可用网络", "Available networks"), w->count);
    }
    set_text(w, VUI_VIBE_BIND_WIFI_SCAN, section);
    set_text(w, VUI_VIBE_BIND_WIFI_NOTE, "2.4 GHz");
}

static void project(wifi_view_t *w)
{
    project_wifi(w);
    if (w->app->page == P_WIFIPW) {
        project_password(w);
    }
}

static void begin_join(wifi_view_t *w, bool saved)
{
    usbd_app_t *a = w->app;
    if (w->owned_join) {
        return;
    }
    const uint8_t generation = a->snap.join_gen;
    if (saved) {
        if (!a->pf.wifi_reconnect) {
            w->failure = PJF_OTHER;
            project(w);
            return;
        }
        a->pf.wifi_reconnect(a->pf.ctx);
    } else {
        if (!a->pf.wifi_join) {
            w->failure = PJF_OTHER;
            project(w);
            return;
        }
        a->pf.wifi_join(a->pf.ctx, w->selected, w->password);
    }
    sync_snapshot(w);
    w->join_watch = a->snap.join_gen;
    w->owned_join = a->snap.join_gen != generation;
    w->reconnecting = saved;
    w->failure = w->owned_join ? PJF_NONE : PJF_OTHER;
    w->short_password = false;
    w->force = true;
    project(w);
    ui_invalidate(a);
}

static void event(vui_handle_t ui, const vui_event_t *e, void *ctx)
{
    (void)ui;
    wifi_view_t *w = ctx;
    usbd_app_t *a = w->app;
    if (!ui_vibe_wifi_active(a) || a->sheet != SH_NONE) {
        return;
    }
    if (w->owned_join && e->action_id != VUI_VIBE_ACT_ID_BACK_PASSWORD && e->action_id != VUI_VIBE_ACT_ID_BACK_WIFI &&
        e->action_id != VUI_VIBE_ACT_ID_PRODUCT_BACK) {
        return;
    }
    haptic(w);
    switch (e->action_id) {
    case VUI_VIBE_ACT_ID_BACK_PASSWORD:
    case VUI_VIBE_ACT_ID_BACK_WIFI:
    case VUI_VIBE_ACT_ID_PRODUCT_BACK:
        (void)ui_vibe_wifi_back(a);
        break;
    case VUI_VIBE_ACT_ID_SCAN:
        if (a->pf.wifi_scan && !a->snap.wifi_scanning) {
            a->pf.wifi_scan(a->pf.ctx);
        }
        break;
    case VUI_VIBE_ACT_ID_FORGET:
        ui_vibe_wifi_request_forget(a);
        break;
    case VUI_VIBE_ACT_ID_SELECT_NETWORKS:
        if (a->page != P_WIFI || e->list != w->list || e->item >= w->count ||
            (w->captured_ssid[0] && strcmp(w->captured_ssid, w->aps[e->item].ssid))) {
            break;
        }
        snprintf(w->selected, sizeof(w->selected), "%s", w->aps[e->item].ssid);
        secret_clear(w->password, sizeof(w->password));
        w->shown = w->short_password = false;
        w->failure = PJF_NONE;
        if (a->snap.wifi_saved && !strcmp(w->selected, a->snap.ssid) && a->pf.wifi_reconnect) {
            ui_vibe_wifi_reconnect(a);
        } else if (w->aps[e->item].open) {
            begin_join(w, false);
        } else {
            keyboard_reset(w);
            show(w, true);
        }
        break;
    case VUI_VIBE_ACT_ID_PASSWORD_KEYBOARD_KEY:
        if (a->page != P_WIFIPW) {
            break;
        }
        if (e->arg == 13) {
            w->short_password = strlen(w->password) < 8 || !factory_network_password_valid(w->password);
            if (!w->short_password) {
                begin_join(w, false);
            }
        } else {
            const size_t n = strlen(w->password);
            if (e->arg == 8 && n) {
                w->password[n - 1] = 0;
            } else if (e->arg >= 32 && e->arg <= 126 && n < USBD_PASS_MAX) {
                w->password[n] = (char)e->arg;
                w->password[n + 1] = 0;
            }
            w->failure = PJF_NONE;
            w->short_password = false;
        }
        break;
    case VUI_VIBE_ACT_ID_TOGGLE_PASSWORD:
        w->shown = !w->shown;
        break;
    default:
        break;
    }
    project(w);
    ui_invalidate(a);
}

bool ui_vibe_wifi_init(usbd_app_t *a)
{
    if (!a) {
        return false;
    }
    if (view(a)) {
        return true;
    }
    wifi_view_t *w = calloc(1, sizeof(*w));
    if (!w) {
        return false;
    }
    w->app = a;
    if (vui_create(&w->ui) != VUI_OK) {
        free(w);
        return false;
    }
    if (a->stride != PG_W) {
#ifdef ESP_PLATFORM
        w->scratch = heap_caps_malloc(PG_W * PG_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        w->scratch = malloc(PG_W * PG_H * sizeof(uint16_t));
#endif
        if (!w->scratch) {
            vui_destroy(w->ui);
            free(w);
            return false;
        }
    }
    w->list = vui_list_bind_component(w->ui, VUI_VIBE_OBJ_KEY_NETWORKS, network_row, w);
    if (w->list == VUI_LIST_NONE || vui_on_event(w->ui, event, w) != VUI_OK) {
        free(w->scratch);
        vui_destroy(w->ui);
        free(w);
        return false;
    }
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_HOME_VISIBLE, false);
    a->vibe_wifi = w;
    return true;
}

void ui_vibe_wifi_destroy(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (w) {
        secret_clear(w->password, sizeof(w->password));
        (void)vui_on_event(w->ui, NULL, NULL);
        vui_destroy(w->ui);
        free(w->scratch);
        free(w);
        a->vibe_wifi = NULL;
    }
}

bool ui_vibe_wifi_active(const usbd_app_t *a)
{
    return view(a) && (a->page == P_WIFI || a->page == P_WIFIPW);
}

void ui_vibe_wifi_open(usbd_app_t *a)
{
    if (!ui_vibe_wifi_init(a)) {
        return;
    }
    wifi_view_t *w = view(a);
    sync_snapshot(w);
    w->clock = a->now;
    w->have_release = true;
    w->release_ms = a->now;
    w->release_x = a->x;
    w->release_y = a->y;
    w->next_poll = w->next_frame = 0;
    w->entered = true;
    secret_clear(w->password, sizeof(w->password));
    w->shown = w->short_password = false;
    if (a->page == P_WIFIPW) {
        snprintf(w->selected, sizeof(w->selected), "%s", a->pw_ssid);
        keyboard_reset(w);
    } else if (a->pf.wifi_scan && !a->frozen) {
        a->pf.wifi_scan(a->pf.ctx);
    }
    pull_networks(w);
    show(w, a->page == P_WIFIPW);
    project(w);
}

void ui_vibe_wifi_leave(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (!w) {
        return;
    }
    if (w->owned_join && a->pf.wifi_cancel) {
        a->pf.wifi_cancel(a->pf.ctx);
    }
    w->owned_join = w->entered = w->contact = false;
    secret_clear(w->password, sizeof(w->password));
    w->shown = false;
    set_text(w, VUI_VIBE_BIND_PASSWORD_DISPLAY, tr(w, "输入密码", "Enter password"));
    vui_pointer_at(w->ui, -100, -100, false, a->now);
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_PASSWORD_VISIBLE, false);
    (void)vui_set_visible(w->ui, VUI_VIBE_BIND_WIFI_VISIBLE, false);
}

bool ui_vibe_wifi_back(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (!ui_vibe_wifi_active(a)) {
        return false;
    }
    if (w->owned_join && a->pf.wifi_cancel) {
        a->pf.wifi_cancel(a->pf.ctx);
    }
    w->owned_join = false;
    w->failure = PJF_NONE;
    secret_clear(w->password, sizeof(w->password));
    vui_pointer_at(w->ui, -100, -100, false, a->now);
    if (a->page == P_WIFIPW) {
        show(w, false);
        project(w);
    } else {
        w->entered = false;
        page_t parent = a->wifi_return;
        if (parent >= P__COUNT || parent == P_WIFI || parent == P_WIFIPW || parent == P_WIFI_DETAIL) {
            parent = P_SETTINGS;
        }
        ui_open_page(a, parent);
    }
    return true;
}

void ui_vibe_wifi_reconnect(usbd_app_t *a)
{
    if (!ui_vibe_wifi_init(a)) {
        return;
    }
    wifi_view_t *w = view(a);
    snprintf(w->selected, sizeof(w->selected), "%s", a->snap.ssid);
    secret_clear(w->password, sizeof(w->password));
    w->shown = false;
    keyboard_reset(w);
    show(w, true);
    begin_join(w, true);
}

void ui_vibe_wifi_confirm_forget(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (!w) {
        return;
    }
    w->owned_join = false;
    secret_clear(w->password, sizeof(w->password));
    if (a->pf.wifi_forget) {
        a->pf.wifi_forget(a->pf.ctx);
    }
    sync_snapshot(w);
    pull_networks(w);
    a->sheet = SH_NONE;
    show(w, false);
    project(w);
}

bool ui_vibe_wifi_tick(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (!ui_vibe_wifi_active(a)) {
        /* Defer destruction until the event callback has unwound. Keep the
         * controller for its detail/forget flow, then release Vibe's inflated
         * assets and page cache so HD capture can reuse contiguous PSRAM. */
        if (w && a->page != P_WIFI_DETAIL)
            ui_vibe_wifi_destroy(a);
        return false;
    }
    const uint32_t delta = a->now - w->clock;
    w->clock = a->now;
    vui_tick(w->ui, delta);
    if (w->owned_join && a->snap.join_gen != w->join_watch) {
        w->owned_join = false;
        w->force = true;
    } else if (w->owned_join && a->snap.join != PJ_TRYING) {
        w->owned_join = false;
        w->force = true;
        if (a->snap.join == PJ_JOINED) {
            secret_clear(w->password, sizeof(w->password));
            w->failure = PJF_NONE;
            if (a->wifi_return == P_NETWORK) {
                ui_open_page(a, P_NETWORK);
                return true;
            }
            show(w, false);
            pull_networks(w);
        } else if (a->snap.join == PJ_FAILED) {
            w->failure = a->snap.join_fail ? a->snap.join_fail : PJF_OTHER;
            if (w->reconnecting) {
                secret_clear(w->password, sizeof(w->password));
            }
        }
    }
    const bool rows_changed = !w->list_loaded || a->snap.scan_gen != w->scan_gen ||
                              w->last_connected != a->snap.wifi_connected || strcmp(w->last_ssid, a->snap.ssid);
    if (rows_changed || (int32_t)(a->now - w->next_poll) >= 0) {
        if (rows_changed) {
            pull_networks(w);
        }
        project(w);
        w->next_poll = a->now + WIFI_POLL_MS;
    }
    if ((int32_t)(a->now - w->next_frame) >= 0) {
        w->next_frame = a->now + FRAME_MS;
        return w->force || usbd_vui_needs_draw(w->ui);
    }
    return w->force;
}

bool ui_vibe_wifi_pointer(usbd_app_t *a, int x, int y, bool pressed, uint32_t now)
{
    wifi_view_t *w = view(a);
    if (!ui_vibe_wifi_active(a) || a->sheet != SH_NONE) {
        return false;
    }
    const bool was_contact = w->contact;
    if (!pressed && was_contact) {
        w->have_release = true;
        w->release_ms = now;
        w->release_x = x;
        w->release_y = y;
    }
    if (pressed && !was_contact) {
        w->contact = true;
        w->x0 = x;
        w->y0 = y;
        w->edge_contact = x < 24 && y > 84;
        /* Match Vibe's same-position page-transition guard: another control
         * remains immediately usable, while a repeated tap cannot type a key
         * revealed underneath the network row that was just selected. */
        const bool repeated = now - a->page_ms < 150 && w->have_release && now - w->release_ms < 150 &&
                              abs(x - w->release_x) <= 24 && abs(y - w->release_y) <= 24;
        w->blocked = repeated || (w->owned_join && !(x >= 2 && x < 86 && y >= 6 && y < 90));
        /* The authored current card has only a Forget control. PORT adds the
         * requested secondary details route without duplicating its renderer. */
        w->current_card = a->page == P_WIFI && a->snap.wifi_saved && x >= 16 && x < 464 && y >= 96 && y < 176;
        w->captured_ssid[0] = 0;
        if (w->blocked) {
            vui_pointer_at(w->ui, -100, -100, false, now);
            return true;
        }
        if (w->current_card) {
            snprintf(w->captured_ssid, sizeof(w->captured_ssid), "%s", a->snap.ssid);
            haptic(w);
            vui_pointer_at(w->ui, -100, -100, false, now);
            return true;
        }
    }
    if (!pressed && was_contact && w->edge_contact && x - w->x0 > 65 && abs(y - w->y0) < 70) {
        w->contact = false;
        vui_pointer_at(w->ui, -100, -100, false, now);
        return ui_vibe_wifi_back(a);
    }
    if (w->blocked) {
        if (!pressed) {
            w->blocked = w->contact = w->current_card = false;
        }
        return true;
    }
    if (w->current_card) {
        if (!pressed) {
            w->contact = w->current_card = false;
            if (!w->owned_join && !strcmp(w->captured_ssid, a->snap.ssid) && abs(x - w->x0) <= TAP_TOLERANCE &&
                abs(y - w->y0) <= TAP_TOLERANCE) {
                haptic(w);
                ui_open_page(a, P_WIFI_DETAIL);
            }
        }
        return true;
    }
    vui_pointer_at(w->ui, x, y, pressed, now);
    if (usbd_vui_needs_draw(w->ui)) {
        a->dirty = prect(0, 0, PG_W, PG_H);
    }
    if (pressed && !was_contact) {
        vui_event_t target;
        w->target_valid = vui_pointer_target(w->ui, &target);
        if (w->target_valid) {
            haptic(w);
            if (target.action_id == VUI_VIBE_ACT_ID_SELECT_NETWORKS && target.item < w->count) {
                snprintf(w->captured_ssid, sizeof(w->captured_ssid), "%s", w->aps[target.item].ssid);
            }
        }
    }
    if (!pressed) {
        w->contact = false;
    }
    return true;
}

void ui_vibe_wifi_invalidate(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (w) {
        w->force = true;
        vui_invalidate(w->ui);
    }
}

prect_t ui_vibe_wifi_render(usbd_app_t *a)
{
    wifi_view_t *w = view(a);
    if (!ui_vibe_wifi_active(a)) {
        return prect(0, 0, 0, 0);
    }
    if (w->force || a->sheet != SH_NONE) {
        vui_invalidate(w->ui);
        w->force = false;
    }
    vui_area_t changed = {0};
    uint16_t *pixels = w->scratch ? w->scratch : a->fb;
    if (!vui_render_changed(w->ui, pixels, &changed)) {
        return prect(0, 0, 0, 0);
    }
    if (w->scratch) {
        for (int y = changed.y; y < changed.y + changed.h; ++y) {
            memcpy(a->fb + y * a->stride + changed.x, w->scratch + y * PG_W + changed.x,
                   (size_t)changed.w * sizeof(uint16_t));
        }
    }
    if (a->page == P_WIFI && a->snap.wifi_saved && !w->owned_join) {
        pg_t g = {.px = a->fb, .stride = a->stride,
                  .clip = prect(changed.x, changed.y, changed.w, changed.h)};
        usbd_icon(&g, "right", 426, 126, 20, 0x949a9d);
    }
    if (w->owned_join && a->page == P_WIFIPW) {
        pg_t g = {.px = a->fb, .stride = a->stride, .clip = prect(changed.x, changed.y, changed.w, changed.h)};
        pg_fill(&g, 0, 224, 480, 233, ARGB(145, 0x090a0b));
    } else if (a->page == P_WIFIPW && !w->go_ready) {
        /* VUI owns the keyboard's drawing and geometry. Shade only its actual
         * GO hit while credentials are incomplete; invalid taps explain the
         * requirement without submitting a network operation. */
        pg_t g = {.px = a->fb, .stride = a->stride, .clip = prect(changed.x, changed.y, changed.w, changed.h)};
        const unsigned count = usbd_vui_hit_count(w->ui);
        for (unsigned i = 0; i < count; ++i) {
            usbd_vui_hit_t h;
            if (usbd_vui_hit_get(w->ui, i, &h) && h.event.action_id == VUI_VIBE_ACT_ID_PASSWORD_KEYBOARD_KEY &&
                h.event.arg == 13) {
                pg_fill(&g, h.x, h.y, h.w, h.h, ARGB(180, 0x090a0b));
            }
        }
    }
    return prect(changed.x, changed.y, changed.w, changed.h);
}

static unsigned action(const usbd_vui_hit_t *h)
{
    switch (h->event.action_id) {
    case VUI_VIBE_ACT_ID_BACK_WIFI:
    case VUI_VIBE_ACT_ID_BACK_PASSWORD:
    case VUI_VIBE_ACT_ID_PRODUCT_BACK:
        return A_BACK;
    case VUI_VIBE_ACT_ID_SCAN:
        return A_RESCAN;
    case VUI_VIBE_ACT_ID_FORGET:
        return A_FORGET;
    case VUI_VIBE_ACT_ID_TOGGLE_PASSWORD:
        return A_EYE;
    case VUI_VIBE_ACT_ID_SELECT_NETWORKS:
        return A_AP0 + h->event.item;
    case VUI_VIBE_ACT_ID_PASSWORD_KEYBOARD_KEY:
        return A_KBD + (h->event.arg < 127 ? h->event.arg : h->event.arg <= 0x101 ? KC_SHIFT : KC_MODE);
    default:
        return A_NONE;
    }
}

int ui_vibe_wifi_hit_list(const usbd_app_t *a, char *out, int cap)
{
    wifi_view_t *w = view(a);
    if (!w || !out || cap <= 2) {
        return 0;
    }
    int n = 1;
    out[0] = '[';
    out[1] = 0;
    bool comma = false;
    char row[256];
    if (a->page == P_WIFI && a->snap.wifi_saved && !w->owned_join) {
        int length = snprintf(row, sizeof(row),
                              "{\"act\":%u,\"kind\":%u,\"name\":\"wifi-current\",\"x\":16,\"y\":96,\"w\":448,\"h\":80}",
                              CURRENT_CARD_HIT, K_LANE);
        if (length > 0 && length < cap - n - 1) {
            memcpy(out + n, row, (size_t)length);
            n += length;
            comma = true;
        }
    }
    const unsigned count = usbd_vui_hit_count(w->ui);
    for (unsigned i = 0; i < count && n < cap; ++i) {
        usbd_vui_hit_t h;
        if (!usbd_vui_hit_get(w->ui, i, &h)) {
            continue;
        }
        unsigned act = action(&h);
        if (w->owned_join && act != A_BACK) {
            continue;
        }
        unsigned kind = h.event.action_id == VUI_VIBE_ACT_ID_PASSWORD_KEYBOARD_KEY ? K_KBD
                        : h.y < 90                                                 ? K_HEADER
                                                                                   : K_LANE;
        int length = snprintf(
            row, sizeof(row),
            "%s{\"act\":%u,\"kind\":%u,\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"vibe_action\":%u,\"arg\":%u,\"item\":%u}",
            comma ? "," : "", act, kind, h.x, h.y, h.w, h.h, h.event.action_id, (unsigned)h.event.arg,
            (unsigned)h.event.item);
        if (length < 0 || length >= (int)sizeof(row) || length >= cap - n - 1) {
            break;
        }
        memcpy(out + n, row, (size_t)length);
        n += length;
        comma = true;
    }
    out[n++] = ']';
    out[n] = 0;
    return n;
}
