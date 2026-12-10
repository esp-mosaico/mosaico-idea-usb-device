// SPDX-License-Identifier: Apache-2.0
// Host preview library: the device UI core plus the fake model behind a flat C
// ABI for Python (ctypes). The framebuffer is exactly what the GSP canvas shows.
#include <stdio.h>
#include <string.h>

#include "usbd_ui.h"
#include "usbd_app_priv.h"

static uint16_t s_fb[PG_W * PG_H];
static usbd_fake_t *s_fake;
static usbd_app_t *s_app;
static char s_overflow[2048];
static int s_overflow_len;

static void on_overflow(int x, int y, int w, float need, const char *first)
{
    char esc[81];
    size_t j = 0;
    const char *src = first ? first : "";
    for (size_t i = 0; src[i] && i < 40 && j + 2 < sizeof(esc); i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            esc[j++] = '\\';
            esc[j++] = (char)c;
        } else if (c >= 0x20) {
            esc[j++] = (char)c;
        }
    }
    esc[j] = '\0';
    int avail = (int)sizeof(s_overflow) - s_overflow_len;
    if (avail > 160) {
        int len = snprintf(s_overflow + s_overflow_len, (size_t)avail,
                           "%s{\"x\":%d,\"y\":%d,\"w\":%d,\"need\":%.1f,\"text\":\"%s\"}",
                           s_overflow_len ? "," : "", x, y, w, need, esc);
        if (len > 0 && len < avail) {
            s_overflow_len += len;
        } else if (s_overflow_len < (int)sizeof(s_overflow)) {
            s_overflow[s_overflow_len] = '\0';
        }
    }
}

int pv_create(int lang)
{
    if (s_app)
        usbd_app_destroy(s_app);
    if (s_fake)
        usbd_fake_destroy(s_fake);
    s_app = NULL;
    s_fake = NULL;
    s_fake = usbd_fake_create();
    if (!s_fake) {
        s_app = NULL;
        return -1;
    }
    usbd_platform_t pf;
    usbd_fake_platform(s_fake, &pf);
    s_app = usbd_app_create(&pf, lang ? USBD_LANG_ZH : USBD_LANG_EN, s_fb, PG_W);
    if (!s_app) {
        usbd_fake_destroy(s_fake);
        s_fake = NULL;
        return -1;
    }
    s_overflow_len = 0;
    s_overflow[0] = 0;
    pg_set_overflow_hook(on_overflow);
    return 0;
}

/* Recreate the UI over the same fake persistent store. The app's transient
 * editor state disappears, while committed preferences and backend counters
 * remain available to the caller. This is a host-only reboot boundary. */
int pv_reboot(void)
{
    if (!s_fake)
        return -1;
    usbd_lang_t lang = s_app ? s_app->lang : USBD_LANG_EN;
    usbd_app_destroy(s_app);
    s_app = NULL;
    usbd_platform_t pf;
    usbd_fake_platform(s_fake, &pf);
    s_app = usbd_app_create(&pf, lang, s_fb, PG_W);
    s_overflow_len = 0;
    s_overflow[0] = 0;
    return s_app ? 0 : -1;
}

typedef struct {
    const char *name;
    unsigned value;
} named_action_t;

/* Names, rather than copied enum numbers, let native journeys resolve the
 * actual production hit rectangles after an implementation changes. */
int pv_actions(char *out, int cap)
{
    static const named_action_t actions[] = {
        {"back", A_BACK},
        {"gear", A_GEAR},
        {"sh_cancel", A_SH_CANCEL},
        {"sh_ok", A_SH_OK},
        {"undo", A_UNDO},
        {"pad_surface", A_SURF_PAD},
        {"draw_surface", A_SURF_DRAW},
        {"scrim", A_SCRIM},
        {"mic", A_MIC},
        {"spk", A_SPK},
        {"clear", A_CLEAR},
        {"ink", A_INK},
        {"done", A_DONE},
        {"tab_pad", A_TAB_PAD},
        {"tab_keys", A_TAB_KEYS},
        {"os", A_OS},
        {"left", A_LEFT},
        {"right", A_RIGHT},
        {"lang_row", A_LANG_ROW},
        {"bri_minus", A_BRI_MINUS},
        {"bri_plus", A_BRI_PLUS},
        {"usb_off", A_USBOFF},
        {"vibe", A_VIBE},
        {"lang_en", A_LANG_EN},
        {"lang_zh", A_LANG_ZH},
        {"wifi", A_WIFI},
        {"rescan", A_RESCAN},
        {"forget", A_FORGET},
        {"eye", A_EYE},
        {"status_help", A_STATUS_HELP},
        {"help", A_HELP},
        {"about", A_ABOUT},
        {"support", A_SUPPORT},
        {"cam_real", A_CAM_REAL},
        {"cam_sign", A_CAM_SIGN},
        {"cam_more", A_CAM_MORE},
        {"cam_motion", A_CAM_MOTION},
        {"cam_red", A_CAM_RED},
        {"cam_green", A_CAM_GREEN},
        {"cam_blue", A_CAM_BLUE},
        {"cam_flip", A_CAM_FLIP},
        {"cam_flash", A_CAM_FLASH},
        {"display_guide", A_DISPLAY_GUIDE},
        {"rate_details", A_RATE_DETAILS},
        {"help_next", A_HELP_NEXT},
        {"help_finish", A_HELP_FINISH},
        {"help_link", A_HELP_LINK},
        {"help_other", A_HELP_OTHER},
        {"input_help", A_INPUT_HELP},
        {"guide_mac", A_GUIDE_MAC},
        {"guide_win", A_GUIDE_WIN},
        {"bri_slider", A_BRI_SLIDER},
        {"storage_reconnect", A_STORAGE_RECONNECT},
        {"edit", A_INPUT_EDIT},
        {"save_keys", A_INPUT_SAVE},
        {"default_keys", A_INPUT_DEFAULTS},
        {"input_mac", A_INPUT_MAC},
        {"input_win", A_INPUT_WIN},
        {"kbd_base", A_KBD},
    };
    int n = snprintf(out, cap > 0 ? (size_t)cap : 0, "{");
    for (unsigned i = 0; i < sizeof(actions) / sizeof(actions[0]); i++) {
        int left = n < cap ? cap - n : 0;
        n += snprintf(left ? out + n : NULL, (size_t)left, "%s\"%s\":%u", i ? "," : "", actions[i].name,
                      actions[i].value);
    }
    static const struct {
        const char *name;
        unsigned base, count;
    } groups[] = {
        {"mode", A_LANE0, PM__COUNT},
        {"sign", A_SIGN0, 4},
        {"help_topic", A_HELP_TOPIC0, 6},
        {"edit_slot", A_INPUT_SLOT0, USBD_INPUT_SLOTS},
        {"category", A_INPUT_CATEGORY0, 3},
        {"pick", A_INPUT_PICK0, USBD_INPUT_ACTIONS},
        {"key", A_KEY0, USBD_INPUT_SLOTS},
        {"ap", A_AP0, USBD_APS},
    };
    for (unsigned group = 0; group < sizeof(groups) / sizeof(groups[0]); group++) {
        for (unsigned i = 0; i < groups[group].count; i++) {
            int left = n < cap ? cap - n : 0;
            n += snprintf(left ? out + n : NULL, (size_t)left, ",\"%s%u\":%u", groups[group].name, i,
                          groups[group].base + i);
        }
    }
    int left = n < cap ? cap - n : 0;
    n += snprintf(left ? out + n : NULL, (size_t)left, "}");
    return n;
}

void pv_tick(uint32_t now)
{
    if (!s_fake || !s_app)
        return;
    usbd_fake_tick(s_fake, now);
    usbd_app_tick(s_app, now);
}

void pv_pointer(int x, int y, int pressed, uint32_t now)
{
    if (!s_app)
        return;
    usbd_app_pointer(s_app, x, y, pressed != 0, now);
}

void pv_key_ai(uint32_t now)
{
    if (!s_app)
        return;
    usbd_app_key_ai(s_app, now);
}

/* Renders pending regions; returns 1 when the framebuffer changed. */
int pv_render(void)
{
    if (!s_app)
        return 0;
    return prect_empty(usbd_app_render(s_app)) ? 0 : 1;
}

const uint16_t *pv_fb(void)
{
    return s_fb;
}

int pv_scenario(const char *name, uint32_t now)
{
    if (!s_fake || !s_app || !name)
        return -1;
    if (!usbd_fake_scenario(s_fake, name, now)) {
        return -1;
    }
    return usbd_app_scenario(s_app, name, now) ? 0 : -1;
}

int pv_set(const char *key, const char *value, uint32_t now)
{
    if (!s_fake || !key || !value)
        return -1;
    return usbd_fake_set(s_fake, key, value, now) ? 0 : -1;
}

/* JSON: page, hits and any text overflow seen since the last call. */
int pv_state(char *out, int cap)
{
    if (!s_app || !out || cap <= 0)
        return 0;
    char hits[8192];
    usbd_app_hit_list(s_app, hits, sizeof(hits));
    int n = snprintf(out, (size_t)cap,
                     "{\"page\":\"%s\",\"sheet\":%u,\"help_topic\":%u,\"help_step\":%u,\"help_outcome\":%d,"
                     "\"camera_sign\":%d,\"camera_module\":%d,\"camera_error\":%d,\"camera_live\":%d,"
                     "\"camera_analysis_mode\":%u,\"camera_analysis_status\":%u,\"camera_regions\":%u,"
                     "\"camera_flip\":%d,\"camera_flash\":%d,\"os_win\":%d,\"tab_keys\":%d,\"hits\":%s,\"overflow\":[%s]}",
                     usbd_app_page_name(s_app), (unsigned)s_app->sheet, (unsigned)s_app->help_topic,
                     (unsigned)s_app->help_step, s_app->help_outcome, s_app->camera_sign, s_app->snap.cam_module,
                     s_app->snap.camera_error, s_app->snap.cam_live, (unsigned)s_app->snap.camera_analysis_mode,
                     (unsigned)s_app->snap.camera_analysis_status, (unsigned)s_app->snap.camera_regions,
                     s_app->snap.camera_flip, s_app->snap.camera_flash, s_app->os_win,
                     s_app->tab_keys, hits, s_overflow);
    s_overflow_len = 0;
    s_overflow[0] = 0;
    return n;
}

int pv_wifi_resources(void) { return s_app && s_app->vibe_wifi != NULL; }

int pv_stats(char *out, int cap)
{
    if (!s_fake || !out || cap <= 0)
        return 0;
    return usbd_fake_stats(s_fake, out, cap);
}
