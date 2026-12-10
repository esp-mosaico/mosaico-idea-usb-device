// SPDX-License-Identifier: Apache-2.0
// Fake PC/USB/Wi-Fi model behind the usbd_platform_t interface. Used by the
// host preview and by the Batch 1 firmware until the real USB core lands.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usbd_ui.h"

#define LINK_MS 900
#define SCAN_MS 1200
#define JOIN_MS 1500

typedef struct {
    bool saved, connected;
    char ssid[33], ip[16];
    int8_t rssi;
    uint8_t channel, generation, link_state;
} wifi_previous_t;

enum { JOIN_AUTO = 0, JOIN_PASSWORD, JOIN_MISSING, JOIN_OTHER, JOIN_SUCCESS };

/* The design's networks. Joining fails for a name not listed here and, on a
 * secured one, for a password starting with "wrong". */
static const usbd_ap_t k_aps[] = {
    {"Mosaico Lab", -48, false}, {"Studio-2.4G", -52, false},  {"Guest", -60, true},
    {"MOSAICO-LAB", -67, false}, {"HOMENET_8A2C", -74, false}, {"ChinaNet-3F", -81, false},
    {"Network 07", -82, false}, {"Network 08", -83, false}, {"Network 09", -84, false},
    {"Network 10", -85, false}, {"Network 11", -86, false}, {"Network 12", -87, false},
    {"Network 13", -88, false}, {"Network 14", -89, false}, {"Network 15", -90, false},
    {"Network 16", -91, false}, {"Network 17", -92, false}, {"Network 18", -93, false},
    {"Network 19", -94, false}, {"Network 20", -95, false}, {"Network 21", -96, false},
    {"Network 22", -97, false}, {"Network 23", -98, false}, {"Network 24", -99, false},
};
#define N_APS ((int)(sizeof(k_aps) / sizeof(k_aps[0])))
#define DEFAULT_SCAN_APS 6
_Static_assert(N_APS == USBD_APS, "Dense scan fixture covers the complete platform capacity");

struct usbd_fake {
    usbd_snapshot_t s;
    bool host; /* a PC is plugged in */
    bool playing, mic_open, frames, streaming;
    uint8_t camera_feed;    /* host selection: bit0 real, bit1 sign */
    bool camera_picture_ready, camera_status_auto;
    uint32_t camera_analysis_t0;
    unsigned camera_controls[3];
    bool frozen;
    uint32_t now, link_t0, last_anim, last_net;
    uint32_t seed;
    /* recorded platform calls (host checks) */
    unsigned haptics, mouse_moves, clicks, right_clicks, keys_down, keys_up, sign_changes, pc_touches, pc_lifts;
    unsigned mouse_press_moves, drag_moves;
    int last_key, last_key_down, last_key_up, last_buttons, wheel;
    uint8_t last_move_buttons;
    bool last_key_mac, last_key_is_down, last_key_down_mac, last_key_up_mac;
    uint8_t fingers; /* simulated fingers on the glass; 0 = 1 */
    int lang_saved;
    usbd_input_prefs_t input_prefs;
    bool input_saved, input_save_fail;
    unsigned input_loads, input_saves, input_save_attempts;
    /* Wi-Fi */
    int n_aps; /* networks the last scan found */
    int scan_count; /* networks the next simulated radio scan finds */
    uint32_t scan_t0, join_t0;
    char join_pass[USBD_PASS_MAX + 1];
    unsigned wifi_scans, wifi_joins, wifi_forgets, wifi_cancels, wifi_reconnects;
    wifi_previous_t wifi_previous;
    bool wifi_restore;
    uint8_t join_result;
};

static void wifi_remember(usbd_fake_t *f)
{
    const usbd_snapshot_t *s = &f->s;
    wifi_previous_t *p = &f->wifi_previous;
    p->saved = s->wifi_saved;
    p->connected = s->wifi_connected;
    snprintf(p->ssid, sizeof(p->ssid), "%s", s->ssid);
    snprintf(p->ip, sizeof(p->ip), "%s", s->dev_ip);
    p->rssi = s->rssi;
    p->channel = s->channel;
    p->generation = s->wifi_gen;
    p->link_state = s->dev_link_state;
    f->wifi_restore = true;
}

static void wifi_restore_previous(usbd_fake_t *f)
{
    if (!f->wifi_restore)
        return;
    usbd_snapshot_t *s = &f->s;
    const wifi_previous_t *p = &f->wifi_previous;
    s->wifi_saved = p->saved;
    s->wifi_connected = p->connected;
    snprintf(s->ssid, sizeof(s->ssid), "%s", p->ssid);
    snprintf(s->dev_ip, sizeof(s->dev_ip), "%s", p->ip);
    s->rssi = p->rssi;
    s->channel = p->channel;
    s->wifi_gen = p->generation;
    s->dev_link_state = p->link_state;
    f->wifi_restore = false;
}

static uint32_t rnd(usbd_fake_t *f)
{
    f->seed = f->seed * 1664525u + 1013904223u;
    return f->seed >> 8;
}

static void derive(usbd_fake_t *f)
{
    usbd_snapshot_t *s = &f->s;
    bool linked = s->link == PL_LINKED;
    bool audio_mode = s->mode == PM_AUDIO || s->mode == PM_DISPLAY;
    s->audio_playing = linked && audio_mode && f->playing;
    s->mic_live = linked && audio_mode && f->mic_open;
    s->display_streaming = linked && s->mode == PM_DISPLAY && f->frames;
    s->display_fps = s->display_streaming ? 60 : 0;
    bool camera_mode = linked && s->mode == PM_CAMERA && f->streaming;
    s->cam_streaming[0] = camera_mode && (f->camera_feed & 1);
    s->cam_streaming[1] = camera_mode && (f->camera_feed & 2);
    s->cam_fps[0] = s->cam_streaming[0] ? 15 : 0;
    s->cam_fps[1] = s->cam_streaming[1] ? 15 : 0;
    s->cam_live = s->cam_module && !s->camera_error && f->camera_picture_ready;
    if (!s->cam_module || s->camera_error) {
        s->camera_analysis_status = 3;
        s->camera_regions = 0;
    } else if (f->camera_status_auto) {
        s->camera_analysis_status = s->camera_analysis_mode == PCM_MOTION && f->now - f->camera_analysis_t0 < 800 ? 1 : 0;
    }
    s->host_up = linked && s->mode == PM_NETWORK && s->wifi_connected;
}

static void design_values(usbd_fake_t *f)
{
    static const uint8_t bands[USBD_BANDS] = {3, 4, 5, 6, 5, 6, 7, 6, 5, 5, 6, 4, 4, 5, 4, 3, 4, 3, 2, 3, 2, 2, 1, 1};
    static const uint8_t rx[USBD_HIST] = {2, 3, 3, 4, 3, 2, 2, 3, 5, 6, 5, 4, 4, 3, 3, 4, 5, 6,
                                          6, 5, 4, 3, 3, 2, 2, 3, 4, 4, 5, 5, 6, 6, 5, 4, 3, 3,
                                          4, 5, 5, 4, 3, 2, 2, 3, 3, 4, 5, 6, 6, 5, 5, 4, 3};
    static const uint8_t tx[USBD_HIST] = {1, 1, 0, 1, 2, 1, 1, 0, 1, 2, 2, 1, 1, 1, 0, 1, 1, 2,
                                          3, 2, 1, 1, 0, 0, 1, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 0,
                                          1, 1, 2, 1, 1, 0, 0, 1, 1, 1, 2, 2, 3, 2, 1, 1, 1};
    usbd_snapshot_t *s = &f->s;
    memcpy(s->bands, bands, sizeof(bands));
    memcpy(s->rx_hist, rx, sizeof(rx));
    memcpy(s->tx_hist, tx, sizeof(tx));
    s->volume = 64;
    s->rate_khz = 48;
    s->rx_kbps = 23400;
    s->tx_kbps = 1800;
    s->rx_bytes = 1240000000ULL;
    s->tx_bytes = 86000000ULL;
    s->rssi = -48;
    s->channel = 6;
    s->wifi_gen = 6;
    s->brightness = 70;
    snprintf(s->clock, sizeof(s->clock), "14:32");
}

static void reset(usbd_fake_t *f)
{
    memset(&f->s, 0, sizeof(f->s));
    usbd_snapshot_t *s = &f->s;
    s->mode = PM_AUDIO;
    s->link = PL_LINKED;
    s->ready_mask = (1u << PM__COUNT) - 1;
    s->storage_ready = true;
    s->storage_blocks = 131072;
    s->cam_module = true;
    s->sign = PSIGN_ONAIR;
    s->wifi_saved = s->wifi_connected = true;
    snprintf(s->ssid, sizeof(s->ssid), "Mosaico Lab");
    snprintf(s->device, sizeof(s->device), "PORT-52FA");
    snprintf(s->firmware, sizeof(s->firmware), "0.1.0");
    snprintf(s->dev_ip, sizeof(s->dev_ip), "192.168.1.42");
    f->host = f->playing = f->mic_open = f->frames = f->streaming = true;
    f->camera_feed = 3;
    f->camera_picture_ready = f->camera_status_auto = true;
    f->camera_analysis_t0 = f->now;
    f->frozen = false;
    f->n_aps = 0;
    f->scan_count = DEFAULT_SCAN_APS;
    f->wifi_restore = false;
    f->join_result = JOIN_AUTO;
    f->input_save_fail = false;
    memset(f->join_pass, 0, sizeof(f->join_pass));
    design_values(f);
    derive(f);
}

static void no_wifi(usbd_snapshot_t *s)
{
    s->ssid[0] = s->dev_ip[0] = 0;
    s->wifi_saved = s->wifi_connected = false;
    s->dev_link_state = 0;
}

static void scan_done(usbd_fake_t *f)
{
    f->n_aps = f->scan_count;
    f->s.wifi_scanning = false;
    f->s.scan_gen++;
}

static void join_done(usbd_fake_t *f)
{
    usbd_snapshot_t *s = &f->s;
    const usbd_ap_t *ap = NULL;
    for (int i = 0; i < N_APS && !ap; i++) {
        ap = strcmp(k_aps[i].ssid, s->join_ssid) == 0 ? &k_aps[i] : NULL;
    }
    if (f->join_result == JOIN_MISSING || (!ap && f->join_result != JOIN_SUCCESS)) {
        s->join = PJ_FAILED;
        s->join_fail = PJF_NOT_FOUND;
    } else if (f->join_result == JOIN_PASSWORD ||
               (f->join_result == JOIN_AUTO && ap && !ap->open &&
                (strlen(f->join_pass) < 8 || strncmp(f->join_pass, "wrong", 5) == 0))) {
        s->join = PJ_FAILED;
        s->join_fail = PJF_PASSWORD;
    } else if (f->join_result == JOIN_OTHER) {
        s->join = PJ_FAILED;
        s->join_fail = PJF_OTHER;
    } else {
        s->join = PJ_JOINED;
        s->join_fail = PJF_NONE;
        snprintf(s->ssid, sizeof(s->ssid), "%s", s->join_ssid);
        s->wifi_saved = s->wifi_connected = true;
        s->rssi = ap ? ap->rssi : -60;
        s->dev_link_state = 0;
        snprintf(s->dev_ip, sizeof(s->dev_ip), "192.168.1.57");
    }
    if (s->join == PJ_FAILED)
        wifi_restore_previous(f);
    else
        f->wifi_restore = false;
    memset(f->join_pass, 0, sizeof(f->join_pass));
    derive(f);
}

/* ---- platform callbacks ------------------------------------------------- */
static void cb_snapshot(void *ctx, usbd_snapshot_t *out)
{
    *out = ((usbd_fake_t *)ctx)->s;
}

static void cb_switch(void *ctx, usbd_mode_t m)
{
    usbd_fake_t *f = ctx;
    if (m == PM_NONE) {
        f->s.link = PL_OFF;
    } else {
        f->s.mode = m;
        f->s.link = PL_LINKING;
        f->link_t0 = f->now;
        if (m == PM_STORAGE) {
            f->s.storage_ejected = false;
            f->s.storage_prevent_removal = false;
        }
    }
    derive(f);
}

static void cb_brightness(void *ctx, uint8_t pct)
{
    ((usbd_fake_t *)ctx)->s.brightness = pct;
}

static void cb_mute(void *ctx, bool mic, bool muted)
{
    usbd_fake_t *f = ctx;
    if (mic) {
        f->s.mic_muted = muted;
    } else {
        f->s.spk_muted = muted;
    }
}

static void cb_sign(void *ctx, usbd_sign_t sign)
{
    ((usbd_fake_t *)ctx)->s.sign = sign;
}

static void cb_camera_control(void *ctx, usbd_camera_control_t control, int value)
{
    usbd_fake_t *f = ctx;
    if ((unsigned)control > PCC_FLASH || (control == PCC_ANALYSIS && (value < PCM_PREVIEW || value > PCM_BLUE)))
        return;
    f->camera_controls[control]++;
    if (control == PCC_ANALYSIS)
        f->s.camera_analysis_mode = (uint8_t)value;
    else if (control == PCC_FLIP)
        f->s.camera_flip = value != 0;
    else
        f->s.camera_flash = value != 0;
    if (control != PCC_FLASH) {
        f->camera_analysis_t0 = f->now;
        f->camera_status_auto = true;
        f->s.camera_regions = 0;
    }
    derive(f);
}

/* A simple synthetic frame belongs only to the fake host platform. Real
 * firmware supplies its own stable RGB565 camera callback. */
static bool cb_camera_picture(void *ctx, pg_t *g, prect_t area)
{
    usbd_fake_t *f = ctx;
    if (!g || !f->s.cam_live || prect_empty(area))
        return false;
    pg_fill(g, area.x, area.y, area.w, area.h, OPQ(0x252C29));
    for (int i = 1; i < 4; i++)
        pg_fill(g, area.x, area.y + area.h * i / 4, area.w, 1, OPQ(0x39413B));
    static const uint32_t colors[] = {0xBB554D, 0x739F6D, 0x668AB1};
    for (int i = 0; i < 3; i++) {
        int col = f->s.camera_flip ? 2 - i : i;
        int w = area.w / 6, h = area.h / 3;
        int x = area.x + area.w / 12 + col * area.w / 3;
        int y = area.y + area.h / 3;
        pg_rrect(g, x, y, w, h, 6, OPQ(colors[i]), 0, 0);
    }
    return true;
}

static void cb_bt(void *ctx, bool on)
{
    ((usbd_fake_t *)ctx)->s.bt_on = on;
}

static void cb_haptic(void *ctx)
{
    ((usbd_fake_t *)ctx)->haptics++;
}

static void cb_mouse(void *ctx, int dx, int dy, int wheel, uint8_t buttons)
{
    usbd_fake_t *f = ctx;
    f->wheel += wheel;
    if (dx || dy) {
        f->mouse_moves++;
        if (buttons)
            f->mouse_press_moves++;
        if (buttons & 1)
            f->drag_moves++;
        f->last_move_buttons = buttons;
    }
    if (buttons && !f->last_buttons) {
        f->clicks++;
        if (buttons & 2) {
            f->right_clicks++;
        }
    }
    f->last_buttons = buttons;
}

static uint8_t cb_fingers(void *ctx)
{
    usbd_fake_t *f = ctx;
    return f->fingers ? f->fingers : 1;
}

static void cb_display_touch(void *ctx, int x, int y, bool down)
{
    usbd_fake_t *f = ctx;
    (void)x;
    (void)y;
    if (down) {
        f->pc_touches++;
    } else {
        f->pc_lifts++;
    }
}

static void cb_key(void *ctx, usbd_key_t key, bool mac, bool down)
{
    usbd_fake_t *f = ctx;
    f->last_key = key;
    f->last_key_mac = mac;
    f->last_key_is_down = down;
    if (down) {
        f->last_key_down = key;
        f->last_key_down_mac = mac;
        f->keys_down++;
    } else {
        f->last_key_up = key;
        f->last_key_up_mac = mac;
        f->keys_up++;
    }
}

static bool cb_input_load(void *ctx, usbd_input_prefs_t *out)
{
    usbd_fake_t *f = ctx;
    f->input_loads++;
    if (!out || !f->input_saved || !usbd_input_prefs_valid(&f->input_prefs))
        return false;
    *out = f->input_prefs;
    return true;
}

static bool cb_input_save(void *ctx, const usbd_input_prefs_t *prefs)
{
    usbd_fake_t *f = ctx;
    f->input_save_attempts++;
    if (f->input_save_fail || !usbd_input_prefs_valid(prefs))
        return false;
    f->input_prefs = *prefs;
    f->input_saved = true;
    f->input_saves++;
    return true;
}

static void cb_sign_changed(void *ctx)
{
    ((usbd_fake_t *)ctx)->sign_changes++;
}

static void cb_save_lang(void *ctx, usbd_lang_t lang)
{
    ((usbd_fake_t *)ctx)->lang_saved = lang;
}

static void cb_wifi_scan(void *ctx)
{
    usbd_fake_t *f = ctx;
    f->wifi_scans++;
    if (!f->frozen) {
        f->s.wifi_scanning = true;
        f->scan_t0 = f->now;
    }
}

static int cb_wifi_list(void *ctx, usbd_ap_t *out, int max)
{
    usbd_fake_t *f = ctx;
    int n = f->n_aps < max ? f->n_aps : max;
    memcpy(out, k_aps, sizeof(k_aps[0]) * (size_t)n);
    return n;
}

static void cb_wifi_join(void *ctx, const char *ssid, const char *password)
{
    usbd_fake_t *f = ctx;
    usbd_snapshot_t *s = &f->s;
    if (!ssid || !password || !ssid[0] || strlen(ssid) > 32 || strlen(password) > USBD_PASS_MAX)
        return;
    if (s->join == PJ_TRYING)
        wifi_restore_previous(f);
    wifi_remember(f);
    f->wifi_joins++;
    s->join_gen++;
    s->join = PJ_TRYING;
    s->join_fail = PJF_NONE;
    snprintf(s->join_ssid, sizeof(s->join_ssid), "%s", ssid);
    snprintf(f->join_pass, sizeof(f->join_pass), "%s", password);
    f->join_t0 = f->now;
}

static void cb_wifi_cancel(void *ctx)
{
    usbd_fake_t *f = ctx;
    if (f->s.join != PJ_TRYING)
        return;
    f->wifi_cancels++;
    wifi_restore_previous(f);
    f->s.join = PJ_IDLE;
    f->s.join_fail = PJF_NONE;
    f->s.join_gen++;
    memset(f->join_pass, 0, sizeof(f->join_pass));
    derive(f);
}

static void cb_wifi_reconnect(void *ctx)
{
    usbd_fake_t *f = ctx;
    if (!f->s.wifi_saved || !f->s.ssid[0])
        return;
    f->wifi_reconnects++;
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", f->s.ssid);
    /* The fake stores no saved password. This placeholder represents an
     * existing profile; join_result can simulate expired or unavailable data. */
    cb_wifi_join(f, ssid, "saved-demo");
}

static void cb_wifi_forget(void *ctx)
{
    usbd_fake_t *f = ctx;
    f->wifi_forgets++;
    if (f->s.join == PJ_TRYING)
        f->s.join_gen++;
    f->wifi_restore = false;
    f->s.join = PJ_IDLE;
    f->s.join_fail = PJF_NONE;
    memset(f->join_pass, 0, sizeof(f->join_pass));
    no_wifi(&f->s);
    derive(f);
}

static void json_ssid(const char *in, char out[199])
{
    static const char hex[] = "0123456789abcdef";
    unsigned at = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && at < 192; p++) {
        if (*p == '"' || *p == '\\') {
            out[at++] = '\\';
            out[at++] = (char)*p;
        } else if (*p < 32) {
            out[at++] = '\\';
            out[at++] = 'u';
            out[at++] = '0';
            out[at++] = '0';
            out[at++] = hex[*p >> 4];
            out[at++] = hex[*p & 15];
        } else
            out[at++] = (char)*p;
    }
    out[at] = 0;
}

int usbd_fake_stats(usbd_fake_t *f, char *out, int cap)
{
    char ssid[199], target[199];
    json_ssid(f->s.ssid, ssid);
    json_ssid(f->s.join_ssid, target);
    const usbd_input_prefs_t *p = &f->input_prefs;
    return snprintf(
        out, (size_t)cap,
        "{\"haptics\":%u,\"mouse_moves\":%u,\"clicks\":%u,\"right_clicks\":%u,\"wheel\":%d,"
        "\"last_buttons\":%d,\"mouse_press_moves\":%u,\"drag_moves\":%u,\"last_move_buttons\":%u,"
        "\"keys_down\":%u,\"keys_up\":%u,\"pc_touches\":%u,\"pc_lifts\":%u,"
        "\"last_key\":%d,\"last_key_mac\":%d,\"last_key_is_down\":%d,"
        "\"last_key_down\":%d,\"last_key_down_mac\":%d,\"last_key_up\":%d,\"last_key_up_mac\":%d,"
        "\"sign_changes\":%u,\"lang_saved\":%d,\"mode\":%d,\"link\":%d,"
        "\"brightness\":%u,\"mic_muted\":%d,\"sign\":%d,\"bt\":%d,\"cam_streaming\":[%d,%d],"
        "\"camera_controls\":[%u,%u,%u],\"camera_analysis_mode\":%u,\"camera_analysis_status\":%u,"
        "\"camera_regions\":%u,\"camera_error\":%d,\"camera_flip\":%d,\"camera_flash\":%d,"
        "\"storage_ready\":%d,\"storage_ejected\":%d,\"storage_error\":%d,\"storage_prevent_removal\":%d,"
        "\"storage_blocks\":%u,\"storage_read_bytes\":%u,\"storage_written_bytes\":%u,"
        "\"wifi_scans\":%u,\"wifi_joins\":%u,\"wifi_forgets\":%u,\"wifi_cancels\":%u,\"wifi_reconnects\":%u,"
        "\"join\":%d,\"join_fail\":%d,\"join_gen\":%u,\"join_ssid\":\"%s\","
        "\"ssid\":\"%s\",\"wifi_connected\":%d,\"wifi_saved\":%d,"
        "\"input_loads\":%u,\"input_saves\":%u,\"input_save_attempts\":%u,\"input_saved\":%d,"
        "\"input_prefs\":{\"version\":%u,\"os_win\":%u,\"tab_keys\":%u,"
        "\"keys\":[%u,%u,%u,%u,%u,%u,%u,%u,%u]}}",
        f->haptics, f->mouse_moves, f->clicks, f->right_clicks, f->wheel, f->last_buttons, f->mouse_press_moves,
        f->drag_moves, (unsigned)f->last_move_buttons, f->keys_down, f->keys_up, f->pc_touches, f->pc_lifts,
        f->last_key, f->last_key_mac, f->last_key_is_down, f->last_key_down, f->last_key_down_mac, f->last_key_up,
        f->last_key_up_mac, f->sign_changes, f->lang_saved, f->s.mode, f->s.link, f->s.brightness, f->s.mic_muted,
        f->s.sign, f->s.bt_on, f->s.cam_streaming[0], f->s.cam_streaming[1], f->camera_controls[0],
        f->camera_controls[1], f->camera_controls[2], (unsigned)f->s.camera_analysis_mode,
        (unsigned)f->s.camera_analysis_status, (unsigned)f->s.camera_regions,
        f->s.camera_error, f->s.camera_flip, f->s.camera_flash,
        f->s.storage_ready, f->s.storage_ejected, f->s.storage_error, f->s.storage_prevent_removal,
        (unsigned)f->s.storage_blocks, (unsigned)f->s.storage_read_bytes, (unsigned)f->s.storage_written_bytes,
        f->wifi_scans, f->wifi_joins,
        f->wifi_forgets, f->wifi_cancels, f->wifi_reconnects, f->s.join, f->s.join_fail, (unsigned)f->s.join_gen,
        target, ssid, f->s.wifi_connected, f->s.wifi_saved, f->input_loads, f->input_saves, f->input_save_attempts,
        f->input_saved, (unsigned)p->version, (unsigned)p->os_win, (unsigned)p->tab_keys, (unsigned)p->keys[0],
        (unsigned)p->keys[1], (unsigned)p->keys[2], (unsigned)p->keys[3], (unsigned)p->keys[4], (unsigned)p->keys[5],
        (unsigned)p->keys[6], (unsigned)p->keys[7], (unsigned)p->keys[8]);
}

usbd_fake_t *usbd_fake_create(void)
{
    usbd_fake_t *f = calloc(1, sizeof(*f));
    if (f) {
        f->seed = 0x5eed;
        f->lang_saved = -1;
        f->last_key = f->last_key_down = f->last_key_up = -1;
        usbd_input_prefs_default(&f->input_prefs);
        reset(f);
    }
    return f;
}

void usbd_fake_destroy(usbd_fake_t *f)
{
    free(f);
}

void usbd_fake_platform(usbd_fake_t *f, usbd_platform_t *out)
{
    memset(out, 0, sizeof(*out));
    out->ctx = f;
    out->snapshot = cb_snapshot;
    out->usb_switch = cb_switch;
    out->set_brightness = cb_brightness;
    out->set_mute = cb_mute;
    out->set_sign = cb_sign;
    out->camera_control = cb_camera_control;
    out->camera_picture = cb_camera_picture;
    out->set_bt = cb_bt;
    out->haptic = cb_haptic;
    out->hid_mouse = cb_mouse;
    out->hid_key = cb_key;
    out->sign_changed = cb_sign_changed;
    out->save_lang = cb_save_lang;
    out->touch_fingers = cb_fingers;
    out->display_touch = cb_display_touch;
    out->wifi_scan = cb_wifi_scan;
    out->wifi_list = cb_wifi_list;
    out->wifi_join = cb_wifi_join;
    out->wifi_forget = cb_wifi_forget;
    out->wifi_cancel = cb_wifi_cancel;
    out->wifi_reconnect = cb_wifi_reconnect;
    out->input_load = cb_input_load;
    out->input_save = cb_input_save;
}

void usbd_fake_tick(usbd_fake_t *f, uint32_t now)
{
    f->now = now;
    derive(f);
    usbd_snapshot_t *s = &f->s;
    if (s->link == PL_LINKING && now - f->link_t0 >= LINK_MS) {
        s->link = f->host ? PL_LINKED : PL_NOHOST;
        derive(f);
    }
    if (f->frozen) {
        return;
    }
    if (s->wifi_scanning && now - f->scan_t0 >= SCAN_MS) {
        scan_done(f);
    }
    if (s->join == PJ_TRYING && now - f->join_t0 >= JOIN_MS) {
        join_done(f);
    }
    if (now - f->last_anim >= 66) {
        f->last_anim = now;
        for (int c = 0; c < USBD_BANDS; c++) {
            int target = 1 + (int)(rnd(f) % (c < 8 ? 7 : c < 16 ? 6 : 4));
            int v = s->bands[c];
            v += target > v ? 1 : target < v ? -1 : 0;
            s->bands[c] = (uint8_t)(v < 0 ? 0 : v > 7 ? 7 : v);
        }
    }
    if (now - f->last_net >= 1000) {
        f->last_net = now;
        memmove(s->rx_hist, s->rx_hist + 1, USBD_HIST - 1);
        memmove(s->tx_hist, s->tx_hist + 1, USBD_HIST - 1);
        s->rx_hist[USBD_HIST - 1] = (uint8_t)(2 + rnd(f) % 5);
        s->tx_hist[USBD_HIST - 1] = (uint8_t)(rnd(f) % 4);
        if (s->host_up) {
            s->rx_kbps = 18000 + rnd(f) % 9000;
            s->tx_kbps = 1200 + rnd(f) % 1200;
            s->rx_bytes += s->rx_kbps * 125ULL;
            s->tx_bytes += s->tx_kbps * 125ULL;
        }
        s->rssi = (int8_t)(-46 - (int)(rnd(f) % 5));
    }
}

static bool truthy(const char *v)
{
    return v && (strcmp(v, "1") == 0 || strcmp(v, "true") == 0 || strcmp(v, "on") == 0);
}

bool usbd_fake_set(usbd_fake_t *f, const char *key, const char *value, uint32_t now)
{
    usbd_snapshot_t *s = &f->s;
    f->now = now;
    if (strcmp(key, "host") == 0) {
        f->host = truthy(value);
        if (s->link != PL_OFF && s->link != PL_LINKING) {
            s->link = f->host ? PL_LINKED : PL_NOHOST;
        }
    } else if (strcmp(key, "mode") == 0) {
        static const char *const names[PM__COUNT] = {"display", "audio", "camera", "input", "network", "storage"};
        for (int i = 0; i < PM__COUNT; i++) {
            if (strcmp(value, names[i]) == 0) {
                s->mode = (usbd_mode_t)i;
                s->link = f->host ? PL_LINKED : PL_NOHOST;
            }
        }
    } else if (strcmp(key, "link") == 0) {
        s->link = strcmp(value, "off") == 0       ? PL_OFF
                  : strcmp(value, "nohost") == 0  ? PL_NOHOST
                  : strcmp(value, "linking") == 0 ? PL_LINKING
                                                  : PL_LINKED;
        f->link_t0 = now;
    } else if (strcmp(key, "playing") == 0) {
        f->playing = truthy(value);
    } else if (strcmp(key, "mic") == 0) {
        f->mic_open = truthy(value);
    } else if (strcmp(key, "muted") == 0) {
        s->mic_muted = truthy(value);
    } else if (strcmp(key, "frames") == 0) {
        f->frames = truthy(value);
    } else if (strcmp(key, "storage_ready") == 0) {
        s->storage_ready = truthy(value);
    } else if (strcmp(key, "storage_ejected") == 0) {
        s->storage_ejected = truthy(value);
    } else if (strcmp(key, "storage_error") == 0) {
        s->storage_error = truthy(value);
    } else if (strcmp(key, "storage_prevent_removal") == 0) {
        s->storage_prevent_removal = truthy(value);
    } else if (strcmp(key, "storage_blocks") == 0) {
        s->storage_blocks = (uint32_t)strtoul(value, NULL, 10);
    } else if (strcmp(key, "storage_read_bytes") == 0) {
        s->storage_read_bytes = (uint32_t)strtoul(value, NULL, 10);
    } else if (strcmp(key, "storage_written_bytes") == 0) {
        s->storage_written_bytes = (uint32_t)strtoul(value, NULL, 10);
    } else if (strcmp(key, "stream") == 0) {
        f->streaming = truthy(value);
    } else if (strcmp(key, "camera_feed") == 0) {
        if (strcmp(value, "real") == 0) f->camera_feed = 1;
        else if (strcmp(value, "sign") == 0) f->camera_feed = 2;
        else if (strcmp(value, "both") == 0) f->camera_feed = 3;
        else if (strcmp(value, "none") == 0) f->camera_feed = 0;
        else return false;
    } else if (strcmp(key, "module") == 0) {
        s->cam_module = truthy(value);
    } else if (strcmp(key, "camera_error") == 0) {
        s->camera_error = truthy(value);
    } else if (strcmp(key, "camera_picture") == 0) {
        f->camera_picture_ready = truthy(value);
    } else if (strcmp(key, "camera_status") == 0) {
        if (strcmp(value, "auto") == 0)
            f->camera_status_auto = true;
        else {
            int status = strcmp(value, "ready") == 0 ? 0 : strcmp(value, "learning") == 0 ? 1 :
                         strcmp(value, "scene") == 0 ? 2 : strcmp(value, "unavailable") == 0 ? 3 : -1;
            if (status < 0)
                return false;
            f->camera_status_auto = false;
            s->camera_analysis_status = (uint8_t)status;
        }
    } else if (strcmp(key, "camera_regions") == 0) {
        int regions = atoi(value);
        if (regions < 0 || regions > 4)
            return false;
        s->camera_regions = (uint8_t)regions;
    } else if (strcmp(key, "wifi") == 0) {
        if (truthy(value)) {
            snprintf(s->ssid, sizeof(s->ssid), "Mosaico Lab");
            snprintf(s->dev_ip, sizeof(s->dev_ip), "192.168.1.42");
            s->wifi_saved = s->wifi_connected = true;
        } else {
            no_wifi(s);
        }
    } else if (strcmp(key, "wifi_gen") == 0) {
        s->wifi_gen = (uint8_t)atoi(value);
    } else if (strcmp(key, "wifi_network_count") == 0) {
        int count = atoi(value);
        if (count < 0 || count > USBD_APS)
            return false;
        f->scan_count = count;
    } else if (strcmp(key, "wifi_lost") == 0) {
        if (!s->wifi_saved)
            return false;
        s->wifi_connected = !truthy(value);
        if (s->wifi_connected)
            snprintf(s->dev_ip, sizeof(s->dev_ip), "192.168.1.42");
        else
            s->dev_ip[0] = 0;
        s->dev_link_state = s->wifi_connected ? 0 : 2;
    } else if (strcmp(key, "join_result") == 0) {
        if (strcmp(value, "auto") == 0)
            f->join_result = JOIN_AUTO;
        else if (strcmp(value, "password") == 0)
            f->join_result = JOIN_PASSWORD;
        else if (strcmp(value, "missing") == 0)
            f->join_result = JOIN_MISSING;
        else if (strcmp(value, "other") == 0)
            f->join_result = JOIN_OTHER;
        else if (strcmp(value, "success") == 0)
            f->join_result = JOIN_SUCCESS;
        else
            return false;
    } else if (strcmp(key, "input_save_fail") == 0) {
        f->input_save_fail = truthy(value);
    } else if (strcmp(key, "sign") == 0) {
        s->sign = (usbd_sign_t)(atoi(value) % PSIGN__COUNT);
    } else if (strcmp(key, "fingers") == 0) {
        f->fingers = (uint8_t)atoi(value);
    } else if (strcmp(key, "freeze") == 0) {
        f->frozen = truthy(value);
    } else if (strcmp(key, "reset") == 0) {
        reset(f);
    } else {
        return false;
    }
    derive(f);
    return true;
}

bool usbd_fake_scenario(usbd_fake_t *f, const char *name, uint32_t now)
{
    if (!f || !name)
        return false;
    static const char *const valid[] = {
        "home",          "home-switching", "home-nohost",       "sheet-switch", "display-guide",     "display-live",
        "audio",         "audio-muted",    "camera",            "camera-draw",  "input-trackpad",    "input-keys",
        "network",       "network-nowifi", "settings",          "language",     "wifi",              "wifi-none",
        "wifi-password", "wifi-password-sym", "wifi-password-joining",
    };
    bool known = false;
    for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
        if (strcmp(name, valid[i]) == 0) {
            known = true;
            break;
        }
    }
    if (!known)
        return false;
    reset(f);
    f->frozen = true;
    f->now = now;
    usbd_snapshot_t *s = &f->s;
    if (strcmp(name, "home-switching") == 0) {
        s->mode = PM_CAMERA;
        s->link = PL_LINKING;
        f->link_t0 = now + 1000000; /* stay linking while frozen */
    } else if (strcmp(name, "home-nohost") == 0) {
        f->host = false;
        s->link = PL_NOHOST;
    } else if (strcmp(name, "display-guide") == 0) {
        s->mode = PM_DISPLAY;
        f->frames = false;
    } else if (strcmp(name, "display-live") == 0) {
        s->mode = PM_DISPLAY;
    } else if (strcmp(name, "audio-muted") == 0) {
        s->mic_muted = true;
    } else if (strcmp(name, "camera") == 0 || strcmp(name, "camera-draw") == 0) {
        s->mode = PM_CAMERA;
    } else if (strcmp(name, "input-trackpad") == 0 || strcmp(name, "input-keys") == 0) {
        s->mode = PM_INPUT;
    } else if (strcmp(name, "network") == 0) {
        s->mode = PM_NETWORK;
    } else if (strcmp(name, "network-nowifi") == 0) {
        s->mode = PM_NETWORK;
        no_wifi(s);
    } else if (strncmp(name, "wifi", 4) == 0) {
        scan_done(f);
        if (strcmp(name, "wifi") == 0) {
            s->wifi_scanning = true;
        } else if (strcmp(name, "wifi-none") == 0) {
            no_wifi(s);
        } else if (strcmp(name, "wifi-password-sym") == 0 || strcmp(name, "wifi-password-joining") == 0) {
            bool failed = strcmp(name, "wifi-password-sym") == 0;
            s->join_gen = 1;
            s->join = failed ? PJ_FAILED : PJ_TRYING;
            s->join_fail = failed ? PJF_PASSWORD : PJF_NONE;
            snprintf(s->join_ssid, sizeof(s->join_ssid), "Mosaico Lab");
        }
    }
    derive(f);
    return true;
}
