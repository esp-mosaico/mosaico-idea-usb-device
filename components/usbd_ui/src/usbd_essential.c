// SPDX-License-Identifier: Apache-2.0
// Approved Essential UI. Every displayed state comes from the platform snapshot.
#include <math.h>
#include "usbd_ui_draw.h"
#include "usbd_help_data.h"
#include "usbd_vibe_wifi.h"

#define L(a, zh, en) ui_tr((a), (zh), (en))
static const char *const mode_names[2][PM__COUNT] = {{"Display", "Audio", "Camera", "Input", "Network", "USB Drive"},
                                                     {"扩展屏", "声卡", "摄像头", "键鼠", "网卡", "U 盘"}};
static const char *const mode_icons[] = {"display", "audio", "camera", "input", "network", "storage"};
static const char *mode_name(const usbd_app_t *a, int mode)
{
    return mode_names[a->lang == USBD_LANG_ZH][mode >= 0 && mode < PM__COUNT ? mode : PM_AUDIO];
}
static bool linked(const usbd_app_t *a)
{
    return a->snap.link == PL_LINKED;
}
static bool display_live(const usbd_app_t *a)
{
    return a->snap.mode == PM_DISPLAY && linked(a) && a->snap.display_streaming;
}
bool ui_storage_locked(const usbd_snapshot_t *s)
{
    return s->mode == PM_STORAGE && s->storage_prevent_removal;
}
bool ui_storage_active(const usbd_snapshot_t *s)
{
    return s->mode == PM_STORAGE && s->link == PL_LINKED && !s->storage_ejected;
}
bool ui_mode_busy(const usbd_snapshot_t *s)
{
    if (ui_storage_locked(s))
        return true;
    if (s->link != PL_LINKED)
        return false;
    switch (s->mode) {
    case PM_DISPLAY:
        return s->display_streaming || s->audio_playing || s->mic_live;
    case PM_AUDIO:
        return s->audio_playing || s->mic_live;
    case PM_CAMERA:
        return s->cam_streaming[0] || s->cam_streaming[1];
    case PM_NETWORK:
        return s->host_up;
    case PM_STORAGE:
        return ui_storage_active(s);
    default:
        return false;
    }
}

/* Keep Latin words intact in mixed Chinese text and move closing punctuation
 * with its preceding token instead of leaving punctuation at a line start. */
static int utf8_bytes(const char *s)
{
    unsigned char c = (unsigned char)s[0];
    if (c == 0)
        return 0;
    if (c < 0x80)
        return 1;
    int want = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    for (int i = 1; i < want; i++) {
        if (((unsigned char)s[i] & 0xC0) != 0x80)
            return 1;
    }
    return want;
}
static uint32_t codepoint(const char *s)
{
    unsigned char c = (unsigned char)s[0];
    int n = utf8_bytes(s);
    if (n == 0)
        return 0;
    if (n == 1)
        return c < 0x80 ? c : 0xFFFD;
    uint32_t cp = c & (n == 2 ? 31U : n == 3 ? 15U : 7U);
    for (int i = 1; i < n; i++)
        cp = (cp << 6) | ((unsigned char)s[i] & 63U);
    return cp;
}
static bool closer(uint32_t cp)
{
    return cp == ',' || cp == '.' || cp == ':' || cp == ';' || cp == '!' || cp == '?' || cp == ')' || cp == ']' ||
           cp == '}' || cp == 0xff0c || cp == 0x3002 || cp == 0xff1a || cp == 0xff1b || cp == 0xff01 || cp == 0xff1f ||
           cp == 0x3001 || cp == 0xff09 || cp == 0x3011 || cp == 0x300b || cp == 0x300d || cp == 0x300f ||
           cp == 0x201d || cp == 0x2019;
}
static bool opener(uint32_t cp)
{
    return cp == '(' || cp == '[' || cp == '{' || cp == 0xff08 || cp == 0x3010 || cp == 0x300a || cp == 0x300c ||
           cp == 0x201c;
}
static bool latin_word(unsigned char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
}
static int token_bytes(const char *s)
{
    if (!latin_word((unsigned char)*s))
        return utf8_bytes(s);
    int n = 1;
    while (latin_word((unsigned char)s[n]) || s[n] == '/' || s[n] == 0x27 || s[n] == '.')
        n++;
    return n;
}
static int words(ui_t *u, int x, int y, int w, int lines, int size, uint32_t rgb, const char *s)
{
    int count = 0;
    while (*s && count < lines) {
        while (*s == ' ' || *s == '\n')
            s++;
        if (!*s)
            break;
        char line[256];
        int n = 0, last_token = -1;
        bool last_open = false;
        const char *begin = s;
        while (begin[n] && begin[n] != '\n') {
            int unit = token_bytes(begin + n), old = n;
            if (n + unit >= (int)sizeof(line))
                break;
            memcpy(line + n, begin + n, (size_t)unit);
            line[n + unit] = 0;
            prun_t r = size == 20 ? body(rgb, line, 0) : title(size, rgb, line, 0);
            if (pg_runs_width(&r, 1) > w) {
                if (last_token > 0 && (closer(codepoint(begin + n)) || last_open))
                    n = last_token;
                break;
            }
            n += unit;
            if (begin[old] != ' ') {
                last_token = old;
                last_open = opener(codepoint(begin + old));
            }
        }
        if (!n) {
            /* A single unbroken identifier can exceed the whole line. */
            while (begin[n] && begin[n] != '\n' && n < (int)sizeof(line) - 5) {
                int unit = utf8_bytes(begin + n);
                memcpy(line + n, begin + n, (size_t)unit);
                line[n + unit] = 0;
                prun_t r = size == 20 ? body(rgb, line, 0) : title(size, rgb, line, 0);
                if (pg_runs_width(&r, 1) > w && n)
                    break;
                n += unit;
            }
        }
        if (!n)
            break;
        int shown = n;
        while (shown > 0 && begin[shown - 1] == ' ')
            shown--;
        memcpy(line, begin, (size_t)shown);
        line[shown] = 0;
        TX(u, x, y + count * (size + 9), w, size + 9, PA_LEFT,
           size == 20 ? body(rgb, line, 0) : title(size, rgb, line, 0));
        s = begin + n;
        count++;
    }
    return count * (size + 9);
}

static void single(ui_t *u, int x, int y, int w, int h, int size, uint32_t color, const char *s, palign_t al)
{
    char buf[160];
    prun_t r = fit(size == 20 ? body(color, s, 0) : title(size, color, s, 0), w, buf, sizeof(buf));
    text(u, x, y, w, h, al, &r, 1);
}
static void card(ui_t *u, int x, int y, int w, int h, int radius)
{
    rr(u, x, y, w, h, (float)radius, OPQ(C_LANE_BG), OPQ(C_LANE_BORDER), 1);
}
static void status_line(ui_t *u, int x, int y, int w, const char *s, bool live)
{
    if (u->g)
        pg_circle(u->g, x + 4, y + 14, 3, OPQ(live ? C_BRAND : C_DIM));
    single(u, x + 16, y, w - 16, 28, 20, live ? C_BRAND : C_DIM, s, PA_LEFT);
}
static const char *summary(const usbd_app_t *a)
{
    const usbd_snapshot_t *s = &a->snap;
    if (s->link == PL_OFF)
        return L(a, "USB 已暂停", "USB paused");
    if (!linked(a))
        return L(a, "连接电脑后使用", "Connect a computer");
    switch (s->mode) {
    case PM_AUDIO:
        if (s->audio_playing && !s->spk_muted && s->mic_live && !s->mic_muted)
            return L(a, "播放与收音中", "Playback and mic");
        if (s->audio_playing && !s->spk_muted)
            return L(a, "正在播放", "Playing");
        if (s->mic_live && !s->mic_muted)
            return L(a, "正在收音", "Microphone in use");
        return s->audio_playing || s->mic_live ? L(a, "已静音", "Muted") : L(a, "等待电脑调用", "Waiting for computer");
    case PM_DISPLAY:
        return s->display_streaming ? L(a, "画面显示中", "Picture is live")
                                    : L(a, "等待电脑画面", "Waiting for picture");
    case PM_CAMERA:
        return s->cam_streaming[0] || s->cam_streaming[1] ? L(a, "电脑使用中", "In use by computer")
                                                          : L(a, "本机预览", "Preview on PORT");
    case PM_NETWORK:
        return !s->wifi_connected ? L(a, "连接 Wi-Fi 后使用", "Connect Wi-Fi first")
               : s->host_up       ? L(a, "正在共享", "Sharing connection")
                                  : L(a, "等待电脑联网", "Waiting for computer");
    case PM_STORAGE:
        return s->storage_error   ? L(a, "U 盘暂不可用", "Drive unavailable")
               : s->storage_ejected && !s->storage_prevent_removal ? L(a, "已安全推出", "Safely ejected")
               : !s->storage_ready ? L(a, "正在准备", "Preparing drive")
                                    : L(a, "电脑已连接", "Computer connected");
    default:
        return L(a, "准备就绪", "Ready");
    }
}
static void home(ui_t *u)
{
    usbd_app_t *a = u->a;
    int m = a->snap.mode >= 0 && a->snap.mode < PM__COUNT ? a->snap.mode : a->last_active_mode;
    single(u, 24, 16, 94, 48, 30, C_INK, "PORT", PA_LEFT);
    status_line(u, 142, 26, 250,
                L(a,
                  a->snap.link == PL_OFF ? "USB 已暂停"
                  : linked(a)            ? "USB 已连接"
                                         : "未连接电脑",
                  a->snap.link == PL_OFF ? "USB paused"
                  : linked(a)            ? "USB connected"
                                         : "No computer"),
                linked(a));
    hit(u, 126, 16, 276, 48, 18, K_HEADER, A_STATUS_HELP);
    ui_icon(u, "settings", 423, 27, 26, C_INK);
    hit(u, 412, 16, 48, 48, 24, K_HEADER, A_GEAR);
    card(u, 24, 80, 432, 226, 28);
    status_line(u, 48, 108, 226, summary(a), ui_mode_busy(&a->snap));
    single(u, 48, 147, 235, 58, m == PM_STORAGE ? 28 : 44, C_INK, mode_name(a, m), PA_LEFT);
    single(u, 48, 230, 180, 36, 24, C_BRAND, L(a, "进入控制", "Open controls"), PA_LEFT);
    ui_icon(u, "arrow", 232, 236, 24, C_BRAND);
    if (u->g)
        usbd_instrument(u->g, m, 292, 124, 136, C_INK, C_BRAND, ui_mode_busy(&a->snap) ? a->now : 0);
    fill(u, 48, 303, 30, 3, OPQ(C_BRAND));
    hit(u, 24, 80, 432, 226, 28, K_BUTTON, (action_t)(A_LANE0 + m));
    single(u, 24, 320, 432, 28, 20, C_DIM, L(a, "切换功能", "SWITCH FUNCTION"), PA_LEFT);
    int n = 0;
    for (int i = 0; i < PM__COUNT; i++)
        if (i != m) {
            int x = 24 + 88 * n++;
            card(u, x, 356, 80, 100, 19);
            ui_icon(u, mode_icons[i], x + 25, 372, 30, C_DIM);
            single(u, x + 3, 416, 74, 30, 20, C_INK,
                   i == PM_STORAGE ? L(a, "U 盘", "Drive")
                   : i == PM_NETWORK ? L(a, "网卡", "Net")
                                     : mode_name(a, i), PA_CENTER);
            if (a->snap.ready_mask & (1u << i))
                hit(u, x, 356, 80, 100, 19, K_BUTTON, (action_t)(A_LANE0 + i));
        }
}

static void storage_amount(uint64_t bytes, char *out, size_t cap)
{
    static const char *const units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    uint64_t scale = 1;
    unsigned unit = 0;
    while (unit + 1 < sizeof(units) / sizeof(units[0]) && bytes / scale >= 1024) {
        scale *= 1024;
        unit++;
    }
    unsigned whole = (unsigned)(bytes / scale);
    unsigned tenth = (unsigned)((bytes % scale) * 10 / scale);
    if (!unit)
        snprintf(out, cap, "%u B", whole);
    else
        snprintf(out, cap, "%u.%u %s", whole, tenth, units[unit]);
}

static void storage(ui_t *u)
{
    usbd_app_t *a = u->a;
    const usbd_snapshot_t *s = &a->snap;
    bool ejected = s->storage_ejected && !s->storage_prevent_removal;
    bool live = linked(a) && s->storage_ready && !s->storage_error && !s->storage_ejected;
    header(u, mode_name(a, PM_STORAGE), A_NONE);
    card(u, 24, 80, 432, 182, 24);
    const char *status = s->storage_error ? L(a, "U 盘暂不可用", "Drive unavailable")
                         : ejected        ? L(a, "已安全推出", "Safely ejected")
                         : !s->storage_ready ? L(a, "正在准备", "Preparing drive")
                         : s->link == PL_OFF ? L(a, "USB 已暂停", "USB paused")
                         : linked(a)      ? L(a, "电脑已连接", "Computer connected")
                                          : L(a, "未连接电脑", "No computer");
    status_line(u, 44, 96, 392, status, live);
    single(u, 44, 138, 292, 28, 20, C_DIM, L(a, "容量", "Capacity"), PA_LEFT);
    uint64_t bytes = (uint64_t)s->storage_blocks * 512;
    char capacity[24], exact[32];
    storage_amount(bytes, capacity, sizeof(capacity));
    snprintf(exact, sizeof(exact), "%llu B", (unsigned long long)bytes);
    single(u, 44, 166, 306, 59, 40, C_INK, bytes ? capacity : "—", PA_LEFT);
    single(u, 44, 225, 306, 26, 20, C_DIM, bytes ? exact : "—", PA_LEFT);
    if (u->g)
        usbd_instrument(u->g, PM_STORAGE, 366, 151, 68, C_INK, live ? C_BRAND : C_DIM, 0);
    const uint32_t totals[] = {s->storage_read_bytes, s->storage_written_bytes};
    for (int i = 0; i < 2; i++) {
        int x = 24 + i * 222;
        card(u, x, 274, 210, 84, 20);
        single(u, x + 16, 283, 178, 28, 20, C_DIM,
               L(a, i ? "已写入" : "电脑接收", i ? "Written" : "Computer read"), PA_LEFT);
        char amount[24];
        storage_amount(totals[i], amount, sizeof(amount));
        single(u, x + 16, 315, 178, 32, 26, C_INK, amount, PA_LEFT);
    }
    if (ejected) {
        single(u, 32, 367, 416, 28, 20, C_DIM,
               L(a, "可切换功能或拔线", "You can change function or unplug."), PA_CENTER);
        button(u, 24, 396, 432, 60, L(a, "重新连接 U 盘", "Reconnect drive"), 24, B_OUTLINE, A_STORAGE_RECONNECT);
    } else {
        words(u, 32, 374, 416, 3, 20, C_DIM,
              s->storage_prevent_removal
                  ? L(a, "电脑暂不允许移除。请关闭文件，并在电脑上推出 U 盘。",
                        "Your computer has locked the drive. Close files and eject it on your computer.")
                  : L(a, "请先在电脑上推出 U 盘，再切换功能或拔线。",
                        "Eject the drive on your computer before changing function or unplugging."));
    }
}
static void display(ui_t *u)
{
    usbd_app_t *a = u->a;
    if (display_live(a)) {
        if (a->pf.display_picture) {
            if (u->g)
                a->pf.display_picture(a->pf.ctx, u->g);
        } else
            ui_pc_picture(u);
        if (a->toast_active && (int32_t)(a->now - a->toast_until) < 0) {
            rr(u, 100, 405, 280, 46, 16, ARGB(220, 0), 0, 0);
            single(u, 100, 405, 280, 46, 20, C_INK, L(a, "按 AI 键返回", "Press AI to return"), PA_CENTER);
        }
        return;
    }
    header(u, mode_name(a, PM_DISPLAY), A_HELP);
    if (u->g)
        usbd_instrument(u->g, PM_DISPLAY, 180, 103, 120, C_INK, C_BRAND, 0);
    single(u, 24, 238, 432, 42, 30, C_INK,
           L(a, linked(a) ? "等待电脑画面" : "请连接电脑", linked(a) ? "Waiting for picture" : "Connect your computer"),
           PA_CENTER);
    words(u, 45, 292, 390, 2, 20, C_DIM,
          L(a, "在电脑上打开显示程序，画面会自动出现。",
            "Open the display app on your computer. The picture appears automatically."));
    button(u, 24, 396, 432, 60, L(a, "连接说明", "Connection guide"), 24, B_PRIMARY, A_DISPLAY_GUIDE);
}
static void audio(ui_t *u)
{
    usbd_app_t *a = u->a;
    const usbd_snapshot_t *s = &a->snap;
    bool on = linked(a) && s->mode == PM_AUDIO;
    bool playing = on && s->audio_playing && !s->spk_muted, mic = on && s->mic_live;
    header(u, mode_name(a, PM_AUDIO), A_HELP);
    card(u, 24, 80, 432, 268, 24);
    status_line(u, 44, 96, 380,
                L(a,
                  !on            ? "未连接电脑"
                  : s->spk_muted ? "扬声器已静音"
                  : playing      ? "正在播放"
                                 : "等待电脑播放",
                  !on            ? "No computer"
                  : s->spk_muted ? "Speaker muted"
                  : playing      ? "Playing"
                                 : "Waiting for playback"),
                playing);
    single(u, 44, 132, 300, 28, 20, C_DIM, L(a, "电脑音量", "Computer volume"), PA_LEFT);
    char value[12];
    snprintf(value, sizeof(value), on ? "%u" : "—", (unsigned)s->volume);
    single(u, 44, 158, 230, 100, 84, C_INK, value, PA_LEFT);
    if (on) {
        prun_t r = title(84, C_INK, value, 0);
        int w = (int)pg_runs_width(&r, 1);
        single(u, 44 + w + 4, 210, 70, 40, 30, C_DIM, "%", PA_LEFT);
    }
    ui_icon(u, s->spk_muted ? "speakerOff" : "speaker", 388, 177, 30, C_DIM);
    if (u->g)
        for (int i = 0; i < 28; i++) {
            int h = playing ? 5 + s->bands[i % USBD_BANDS] * 4 : 3;
            pg_rrect(u->g, 44 + i * 14, 285 - h / 2, 9, h, 2, OPQ(playing ? C_BRAND : C_LANE_BORDER), 0, 0);
        }
    ui_icon(u, "lock", 44, 314, 19, C_DIM);
    single(u, 71, 308, 330, 29, 20, C_DIM, L(a, "跟随电脑", "Follows computer"), PA_LEFT);
    for (int i = 0; i < 2; i++) {
        int x = 24 + i * 222;
        bool muted = i ? s->spk_muted : s->mic_muted;
        card(u, x, 360, 210, 96, 23);
        ui_icon(u, i ? (muted ? "speakerOff" : "speaker") : (muted ? "micOff" : "mic"), x + 16, 393, 30,
                muted ? C_BRAND : C_INK);
        single(u, x + 61, 374, 139, 34, 24, C_INK, L(a, i ? "扬声器" : "麦克风", i ? "Speaker" : "Mic"), PA_LEFT);
        const char *sub =
            muted ? L(a, "已静音", "Muted")
            : !on ? L(a, "未在使用", "Not in use")
            : i   ? L(a, s->audio_playing ? "声音开启" : "未在使用", s->audio_playing ? "Sound on" : "Not in use")
                  : L(a, mic ? "正在收音" : "未在使用", mic ? "In use" : "Not in use");
        single(u, x + 61, 408, 139, 28, 20, muted ? C_BRAND : C_DIM, sub, PA_LEFT);
        hit(u, x, 360, 210, 96, 23, K_BUTTON, i ? A_SPK : A_MIC);
    }
}
static void camera_corner_matte(ui_t *u, prect_t r, int radius)
{
    for (int y = 0; y < radius; ++y) {
        int cut = 0;
        int dy = 2 * radius - 2 * y - 1;
        while (cut < radius) {
            int dx = 2 * radius - 2 * cut - 1;
            if (dx * dx + dy * dy <= 4 * radius * radius)
                break;
            ++cut;
        }
        fill(u, r.x, r.y + y, cut, 1, OPQ(C_BLACK));
        fill(u, r.x + r.w - cut, r.y + y, cut, 1, OPQ(C_BLACK));
        fill(u, r.x, r.y + r.h - y - 1, cut, 1, OPQ(C_BLACK));
        fill(u, r.x + r.w - cut, r.y + r.h - y - 1, cut, 1, OPQ(C_BLACK));
    }
}

static void camera_frame(ui_t *u, bool outer)
{
    if (!u->g)
        return;
    /* The picture replaces the card interior. Evaluate the original rounded
     * shape only where its outer edge or visible outline can affect pixels.
     * Disjoint clips preserve the exact antialiasing and blend each pixel once. */
    static const prect_t outside[] = {
        {24, 80, 432, 1}, {24, 331, 432, 1}, {24, 81, 1, 250}, {455, 81, 1, 250},
    };
    static const prect_t outline[] = {
        {24, 80, 24, 24}, {48, 80, 384, 2}, {432, 80, 24, 24},
        {24, 104, 2, 204}, {454, 104, 2, 204},
        {24, 308, 24, 24}, {48, 330, 384, 2}, {432, 308, 24, 24},
    };
    const prect_t *clips = outer ? outside : outline;
    size_t count = outer ? sizeof(outside) / sizeof(outside[0]) : sizeof(outline) / sizeof(outline[0]);
    for (size_t i = 0; i < count; ++i) {
        pg_t g = *u->g;
        g.clip = prect_intersect(g.clip, clips[i]);
        pg_rrect(&g, 24, 80, 432, 252, 23, outer ? OPQ(C_LANE_BG) : 0, OPQ(C_LANE_BORDER), 1);
    }
}

static void camera(ui_t *u)
{
    usbd_app_t *a = u->a;
    bool sign = a->camera_sign;
    const usbd_snapshot_t *s = &a->snap;
    header(u, mode_name(a, PM_CAMERA), A_HELP);
    int ph = sign ? 207 : 252;
    bool preview_ready = false;
    if (u->g) {
        pg_t g = *u->g;
        g.clip = prect_intersect(g.clip, prect(25, 81, 430, ph - 2));
        if (sign) {
            card(u, 24, 80, 432, ph, 23);
            ui_sign(a, &g, prect(102, 80, 276, 207), true);
        } else if (s->cam_module && !s->camera_error && a->pf.camera_picture) {
            /* Cover the complete window with the 4:3 stage, without stretching.
             * The clipped excess is shared equally above and below. */
            const prect_t window = prect(25, 81, 430, 250);
            int height = (window.w * 3 + 3) / 4;
            preview_ready = a->pf.camera_picture(a->pf.ctx, &g,
                prect(window.x, window.y + (window.h - height) / 2, window.w, height));
            if (preview_ready) {
                camera_frame(u, true);
                camera_corner_matte(u, window, 22);
                camera_frame(u, false);
            }
        }
        if (!sign && !preview_ready)
            card(u, 24, 80, 432, ph, 23);
    }
    if (!sign && !s->cam_module) {
        ui_icon(u, "camera", 224, 116, 32, C_DIM);
        single(u, 40, 160, 400, 40, 28, C_INK, L(a, "未插入摄像头", "No camera module"), PA_CENTER);
        single(u, 40, 205, 400, 28, 20, C_DIM, L(a, "检查左侧摄像头模块", "Check the module in the left slot."),
               PA_CENTER);
        button(u, 126, 250, 228, 60, L(a, "预览信号牌", "Preview sign"), 24, B_OUTLINE, A_CAM_SIGN);
    } else if (!sign && (s->camera_error || !preview_ready)) {
        ui_icon(u, "camera", 224, s->camera_error ? 152 : 163, 32, C_DIM);
        single(u, 40, s->camera_error ? 194 : 210, 400, 40, s->camera_error ? 28 : 24, C_INK,
               L(a, s->camera_error ? "相机连接异常" : "等待画面",
                 s->camera_error ? "Camera connection error" : "Waiting for camera picture"), PA_CENTER);
        if (s->camera_error)
            single(u, 40, 236, 400, 28, 20, C_DIM, L(a, "正在自动重连…", "Reconnecting automatically…"), PA_CENTER);
    } else {
        bool used = linked(a) && s->mode == PM_CAMERA && s->cam_streaming[sign ? 1 : 0];
        const char *badge = used         ? L(a, "电脑使用中", "In use by computer")
                            : !linked(a) ? L(a, "本机预览 · 未接电脑", "Preview · no computer")
                                         : L(a, "本机预览", "Local preview");
        prun_t r = body(used ? C_BRAND : C_INK, badge, 0);
        int bw = (int)ceilf(pg_runs_width(&r, 1)) + 20;
        rr(u, 38, 92, bw, 32, 7, ARGB(224, 0x050807), 0, 0);
        single(u, 48, 94, bw - 20, 28, 20, used ? C_BRAND : C_INK, badge, PA_LEFT);
    }
    if (sign) {
        single(u, 36, 252, 408, 28, 20, C_DIM, "ESP-Mosaico Sign · Windows / Linux", PA_CENTER);
        const char *icons[] = {"clock", "air", "away", "pen"};
        const char *zh[] = {"时钟", "直播牌", "暂离牌", "手写"}, *en[] = {"Clock", "On air", "Away", "Draw"};
        for (int i = 0; i < 4; i++) {
            int x = 24 + i * 111;
            bool active = s->sign == (usbd_sign_t)i;
            rr(u, x, 299, 100, 76, 18, OPQ(active ? C_LANE_ON_BG : C_LANE_BG), OPQ(active ? C_BRAND : C_LANE_BORDER),
               1);
            ui_icon(u, icons[i], x + 37, 309, 25, active ? C_BRAND : C_DIM);
            single(u, x + 4, 338, 92, 31, 24, active ? C_BRAND : C_INK, L(a, zh[i], en[i]), PA_CENTER);
            hit(u, x, 299, 100, 76, 18, K_BUTTON, (action_t)(A_SIGN0 + i));
        }
    } else {
        if (a->pf.camera_control) {
            rr(u, 386, 90, 59, 59, 14, ARGB(232, C_BLACK), OPQ(C_LANE_BORDER), 1);
            if (u->g)
                for (int i = 0; i < 3; i++)
                    pg_circle(u->g, 407 + i * 8, 107, 2, OPQ(C_INK));
            single(u, 389, 116, 53, 27, 20, C_INK, L(a, "更多", "More"), PA_CENTER);
            hit(u, 386, 90, 59, 59, 14, K_BUTTON, A_CAM_MORE);
        }
        if (preview_ready) {
            char targets[48];
            const char *state;
            if (s->camera_analysis_mode == PCM_PREVIEW)
                state = L(a, "仅预览", "Preview only");
            else if (s->camera_analysis_status == 1)
                state = L(a, "保持平稳", "Hold steady");
            else if (s->camera_analysis_status == 2)
                state = L(a, "画面变化 · 保持平稳", "Scene changed · hold steady");
            else if (s->camera_analysis_status == 3)
                state = L(a, "检测不可用", "Detection unavailable");
            else if (s->camera_regions) {
                unsigned count = s->camera_regions > 4 ? 4 : s->camera_regions;
                snprintf(targets, sizeof(targets), L(a, "%u 处目标", count == 1 ? "%u target" : "%u targets"), count);
                state = targets;
            } else
                state = L(a, s->camera_analysis_mode == PCM_MOTION ? "等待移动" : "未发现色块",
                          s->camera_analysis_mode == PCM_MOTION ? "Waiting for motion" : "No color regions");
            prun_t r = body(C_INK, state, 0);
            int bw = (int)ceilf(pg_runs_width(&r, 1)) + 20;
            rr(u, 38, 292, bw, 31, 7, ARGB(224, 0x050807), 0, 0);
            single(u, 48, 293, bw - 20, 28, 20, C_INK, state, PA_LEFT);
        }
        const char *hint = L(a, linked(a) ? "电脑选择 ESP-Mosaico Camera" : "请用 USB 连接电脑",
                             linked(a) ? "Select ESP-Mosaico Camera" : "Connect your computer with USB");
        prun_t line = body(C_DIM, hint, 0);
        int width = (int)ceilf(pg_runs_width(&line, 1));
        if (width > 402)
            width = 402;
        int start = 24 + (432 - width - 30) / 2;
        ui_icon(u, "usb", start, 352, 22, C_DIM);
        single(u, start + 30, 344, width, 31, 20, C_DIM, hint, PA_LEFT);
    }
    rr(u, 24, 387, 432, 69, 18, 0, OPQ(C_LANE_BORDER), 1);
    float to = sign ? 1.f : 0.f, from = 1.f - to;
    float selected = to;
    if (a->camera_tab_anim) {
        float progress = (float)(a->now - a->camera_tab_ms) / 220.f;
        if (progress > 1.f) {
            progress = 1.f;
        } else if (progress < 0.f) {
            progress = 0.f;
        }
        float eased = 1.f - (1.f - progress) * (1.f - progress) * (1.f - progress);
        selected = from + (to - from) * eased;
    }
    rr(u, 28 + (int)lroundf(215 * selected), 391, 209, 61, 13, OPQ(C_INK), 0, 0);
    for (int i = 0; i < 2; i++) {
        int x = 28 + i * 215;
        uint32_t ink = (sign == (i == 1)) ? C_BLACK : C_INK;
        ui_icon(u, i ? "air" : "camera", x + 44, 410, 25, ink);
        single(u, x + 77, 397, 123, 48, 24, ink, L(a, i ? "信号牌" : "实拍", i ? "Sign" : "Camera"), PA_LEFT);
        hit(u, x, 392, 209, 59, 13, K_BUTTON, i ? A_CAM_SIGN : A_CAM_REAL);
    }
}
static void draw(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, L(a, "手写", "Draw"), A_UNDO);
    card(u, 32, 80, 416, 312, 20);
    if (u->g) {
        pg_t g = *u->g;
        g.clip = prect_intersect(g.clip, prect(33, 81, 414, 310));
        ui_draw_strokes(a, &g, prect(32, 80, 416, 312));
    }
    if (!a->npts)
        single(u, 48, 214, 384, 40, 24, C_DIM, L(a, "在这里写写画画", "Make your mark"), PA_CENTER);
    hit(u, 32, 80, 416, 312, 20, K_SURFACE, A_SURF_DRAW);
    button(u, 24, 404, 136, 60, L(a, "清空", "Clear"), 24, B_OUTLINE, A_CLEAR);
    button(u, 172, 404, 136, 60, L(a, "笔色", "Ink"), 24, B_OUTLINE, A_INK);
    button(u, 320, 404, 136, 60, L(a, "完成", "Done"), 24, B_PRIMARY, A_DONE);
}
static void format_rate(uint32_t kbps, char *out, size_t n)
{
    uint32_t tenth = (kbps + 50) / 100;
    snprintf(out, n, "%u.%u", (unsigned)(tenth / 10), (unsigned)(tenth % 10));
}
static void network(ui_t *u)
{
    usbd_app_t *a = u->a;
    const usbd_snapshot_t *s = &a->snap;
    header(u, mode_name(a, PM_NETWORK), A_HELP);
    if (!s->wifi_saved) {
        if (u->g)
            usbd_instrument(u->g, PM_NETWORK, 192, 109, 96, C_INK, C_BRAND, 0);
        single(u, 24, 229, 432, 42, 32, C_INK, L(a, "先连接 Wi-Fi", "Connect Wi-Fi first"), PA_CENTER);
        words(u, 52, 291, 376, 2, 20, C_DIM,
              L(a, "连上无线网络后，就能分享给电脑。", "Join a wireless network to share it with your computer."));
        button(u, 24, 396, 432, 60, L(a, "选择 Wi-Fi", "Choose Wi-Fi"), 24, B_PRIMARY, A_WIFI);
        return;
    }
    bool live = s->wifi_connected && linked(a) && s->host_up;
    ui_icon(u, "network", 149, 111, 30, C_DIM);
    ui_icon(u, "usb", 299, 111, 30, C_DIM);
    fill(u, 195, 126, 87, 2, OPQ(C_LANE_BORDER));
    if (live)
        fill(u, 195 + (int)(a->now % 1600) * 71 / 1600, 126, 16, 2, OPQ(C_BRAND));
    const char *state = !s->wifi_connected ? L(a, "Wi-Fi 已断开", "Wi-Fi disconnected")
                        : !linked(a)       ? L(a, "请连接电脑", "Connect your computer")
                        : live             ? L(a, "正在共享", "Sharing connection")
                                           : L(a, "等待电脑联网", "Waiting for computer");
    single(u, 24, 157, 432, 44, 32, live ? C_BRAND : C_INK, state, PA_CENTER);
    card(u, 24, 228, 432, 84, 24);
    ui_icon(u, "network", 41, 254, 30, s->wifi_connected ? C_BRAND : C_DIM);
    single(u, 86, 239, 326, 34, 24, C_INK, s->ssid, PA_LEFT);
    single(u, 86, 274, 326, 28, 20, C_DIM,
           L(a, s->wifi_connected ? "已连接" : "连接中断", s->wifi_connected ? "Connected" : "Disconnected"), PA_LEFT);
    ui_icon(u, "right", 421, 259, 22, C_DIM);
    hit(u, 24, 228, 432, 84, 24, K_BUTTON, A_WIFI);
    rr(u, 24, 324, 432, 59, 17, 0, OPQ(C_LANE_BORDER), 1);
    char rx[16], tx[16], value[48];
    format_rate(s->rx_kbps, rx, sizeof(rx));
    format_rate(s->tx_kbps, tx, sizeof(tx));
    snprintf(value, sizeof(value), "↓ %s Mbps", live ? rx : s->wifi_connected && linked(a) ? "0" : "—");
    single(u, 38, 324, 193, 59, 20, C_DIM, value, PA_CENTER);
    snprintf(value, sizeof(value), "↑ %s Mbps", live ? tx : s->wifi_connected && linked(a) ? "0" : "—");
    single(u, 237, 324, 178, 59, 20, C_DIM, value, PA_CENTER);
    ui_icon(u, "right", 422, 344, 20, C_DIM);
    hit(u, 24, 324, 432, 59, 17, K_BUTTON, A_RATE_DETAILS);
    ui_icon(u, "info", 28, 423, 20, C_DIM);
    words(u, 58, 414, 390, 2, 20, C_DIM,
          L(a,
            live                ? "共享时，Wi-Fi 远程管理暂停。"
            : s->wifi_connected ? "电脑启用 ESP-Mosaico Network 后，即可上网。"
                                : "重新连接 Wi-Fi 后，会自动恢复共享。",
            live                ? "Remote management pauses while sharing."
            : s->wifi_connected ? "Enable ESP-Mosaico Network on your computer."
                                : "Sharing resumes when Wi-Fi reconnects."));
}
static void settings(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, L(a, "设置", "Settings"), A_NONE);
    card(u, 24, 80, 432, 158, 24);
    ui_icon(u, "network", 44, 106, 30, C_DIM);
    single(u, 97, 89, 322, 32, 24, C_INK, "Wi-Fi", PA_LEFT);
    single(u, 97, 125, 322, 28, 20, C_DIM, a->snap.wifi_saved ? a->snap.ssid : L(a, "尚未配置", "Not configured"),
           PA_LEFT);
    ui_icon(u, "right", 421, 112, 22, C_DIM);
    hit(u, 24, 80, 432, 84, 24, K_BUTTON, A_WIFI);
    fill(u, 40, 164, 400, 1, OPQ(C_LANE_BORDER));
    ui_icon(u, "language", 44, 184, 30, C_DIM);
    single(u, 97, 166, 155, 72, 24, C_INK, L(a, "语言", "Language"), PA_LEFT);
    single(u, 251, 166, 160, 72, 20, C_DIM, L(a, "简体中文", "English"), PA_RIGHT);
    ui_icon(u, "right", 421, 192, 22, C_DIM);
    hit(u, 24, 166, 432, 72, 20, K_BUTTON, A_LANG_ROW);
    card(u, 24, 250, 432, 126, 24);
    ui_icon(u, "sun", 40, 265, 28, C_DIM);
    single(u, 80, 260, 220, 39, 24, C_INK, L(a, "亮度", "Brightness"), PA_LEFT);
    int bri = a->brightness_dragging ? a->brightness_preview : a->snap.brightness;
    char value[12];
    snprintf(value, sizeof(value), "%u%%", (unsigned)bri);
    single(u, 307, 260, 131, 39, 28, C_INK, value, PA_RIGHT);
    button(u, 40, 307, 59, 59, "−", 28, B_OUTLINE, A_BRI_MINUS);
    button(u, 381, 307, 59, 59, "+", 28, B_OUTLINE, A_BRI_PLUS);
    rr(u, 113, 331, 254, 10, 5, OPQ(0x343A30), 0, 0);
    int p = 113 + (bri - 10) * 254 / 90;
    rr(u, 113, 331, p - 113, 10, 5, OPQ(C_BRAND), 0, 0);
    if (u->g) {
        pg_circle(u->g, p, 336, 14, OPQ(C_INK));
        pg_circle(u->g, p, 336, 7, OPQ(C_BLACK));
    }
    hit(u, 107, 307, 266, 59, 10, K_SURFACE, A_BRI_SLIDER);
    card(u, 24, 388, 432, 68, 24);
    ui_icon(u, "help", 44, 408, 28, C_DIM);
    single(u, 97, 388, 312, 68, 24, C_INK, L(a, "帮助与设备", "Help & device"), PA_LEFT);
    ui_icon(u, "right", 421, 411, 22, C_DIM);
    hit(u, 24, 388, 432, 68, 24, K_BUTTON, A_SUPPORT);
}
static void language(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, L(a, "语言", "Language"), A_NONE);
    for (int i = 0; i < 2; i++) {
        int y = 100 + i * 124;
        bool selected = (i == 0) == (a->lang == USBD_LANG_ZH);
        card(u, 24, y, 432, 108, 24);
        if (selected)
            rr(u, 24, y, 432, 108, 24, 0, OPQ(C_BRAND), 1);
        rr(u, 44, y + 28, 52, 52, 16, 0, OPQ(C_LANE_BORDER), 1);
        single(u, 44, y + 28, 52, 52, 32, selected ? C_BRAND : C_INK, i ? "A" : "文", PA_CENTER);
        single(u, 116, y + 30, 275, 48, 28, selected ? C_BRAND : C_INK, i ? "English" : "简体中文", PA_LEFT);
        if (selected) {
            ui_icon(u, "check", 410, y + 40, 28, C_BRAND);
        }
        hit(u, 24, y, 432, 108, 24, K_BUTTON, i ? A_LANG_EN : A_LANG_ZH);
    }
}
static void about(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, L(a, "设备与维护", "Device & maintenance"), A_NONE);
    card(u, 24, 80, 432, 177, 24);
    const char *labels[] = {L(a, "设备", "Device"), L(a, "固件", "Firmware"), L(a, "设备地址", "Device address")};
    const char *values[] = {a->snap.device, a->snap.firmware,
                            a->snap.dev_ip[0] ? a->snap.dev_ip
                            : a->snap.host_up ? L(a, "共享时停用", "Paused while sharing")
                                              : "—"};
    for (int i = 0; i < 3; i++) {
        single(u, 42, 80 + i * 59, 145, 59, 20, C_DIM, labels[i], PA_LEFT);
        single(u, 193, 80 + i * 59, 245, 59, 22, C_INK, values[i], PA_RIGHT);
        if (i < 2)
            fill(u, 42, 138 + i * 59, 396, 1, OPQ(C_LANE_BORDER));
    }
    status_line(u, 24, 269, 432,
                L(a,
                  a->snap.link == PL_OFF ? "USB 已暂停"
                  : linked(a)            ? "已连接电脑"
                                         : "未连接电脑",
                  a->snap.link == PL_OFF ? "USB paused"
                  : linked(a)            ? "Computer connected"
                                         : "No computer"),
                linked(a));
    button(u, 24, 312, 432, 64,
           L(a, a->snap.link == PL_OFF ? "恢复 USB" : "暂停 USB", a->snap.link == PL_OFF ? "Resume USB" : "Pause USB"),
           24, B_OUTLINE, A_USBOFF);
    button(u, 24, 388, 432, 64, "Vibe Mode", 24, B_OUTLINE, A_VIBE);
}
static void support(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, L(a, "帮助与设备", "Help & device"), A_NONE);
    for (int i = 0; i < 6; i++) {
        int x = 24 + (i % 2) * 222, y = 80 + (i / 2) * 104;
        card(u, x, y, 210, 94, 22);
        ui_icon(u, usbd_help_topics[i].icon, x + 90, y + 13, 29, C_DIM);
        single(u, x + 8, y + 49, 194, 34, 24, C_INK, usbd_help_topics[i].label[a->lang == USBD_LANG_ZH], PA_CENTER);
        hit(u, x, y, 210, 94, 22, K_BUTTON, (action_t)(A_HELP_TOPIC0 + i));
    }
    button(u, 24, 396, 432, 60, L(a, "设备与维护", "Device & maintenance"), 24, B_OUTLINE, A_ABOUT);
}
static void help(ui_t *u)
{
    usbd_app_t *a = u->a;
    int lang = a->lang == USBD_LANG_ZH;
    const usbd_help_topic_t *topic = &usbd_help_topics[a->help_topic < 6 ? a->help_topic : 0];
    header(u, topic->label[lang], A_NONE);
    if (!a->help_outcome) {
        char step[32];
        snprintf(step, sizeof(step), L(a, "第 %u / 3 步", "Step %u / 3"), (unsigned)a->help_step + 1);
        single(u, 24, 80, 270, 27, 20, C_DIM, step, PA_LEFT);
        for (int i = 0; i < 3; i++)
            rr(u, 360 + i * 34, 92, 28, 3, 2, OPQ(i <= a->help_step ? C_BRAND : C_LANE_BORDER), 0, 0);
    }
    int y = a->help_outcome ? 80 : 119, h = a->help_outcome ? 304 : 265;
    card(u, 24, y, 432, h, 24);
    const usbd_help_step_t *step = &topic->steps[a->help_step < 3 ? a->help_step : 0];
    const char *title_s = a->help_outcome ? L(a, "检查后仍未恢复？", "Still not working?") : step->title[lang];
    const char *body_s = a->help_outcome ? topic->advice[lang] : step->body[lang];
    bool paused = !a->help_outcome && a->help_step == 0 && a->snap.link == PL_OFF;
    bool prerequisite =
        !a->help_outcome && a->help_step == 0 && (paused || (topic->mode >= 0 && a->snap.mode != topic->mode));
    char need[80];
    if (prerequisite) {
        snprintf(need, sizeof(need), L(a, "先启用%s", "Enable %s first"), mode_name(a, topic->mode));
        title_s = paused ? L(a, "USB 已暂停", "USB paused") : need;
        body_s = paused ? L(a, "请恢复 USB 后重试。", "Resume USB and try again.")
                        : L(a, "切换 USB 功能后，电脑会重新识别设备。",
                            "The computer will reconnect when you change the USB function.");
    }
    ui_icon(u, a->help_outcome ? "help" : topic->icon, 40, y + 16, 32, C_BRAND);
    int head = words(u, 82, y + 16, 356, 2, 26, C_INK, title_s);
    int bh = words(u, 40, y + 24 + head, 400, 4, 20, C_DIM, body_s);
    if (a->help_outcome && bh <= 87)
        words(u, 40, y + 34 + head + bh, 400, 2, 20, C_DIM,
              L(a, "请在电脑端确认结果。", "Confirm the result on your computer."));
    if (a->help_outcome || prerequisite || step->action[0])
        button(u, 40, y + h - 76, 400, 60,
               a->help_outcome ? L(a, "设备信息", "Device info")
               : paused        ? L(a, "恢复 USB", "Resume USB")
               : prerequisite  ? L(a, "打开控制", "Open controls")
                               : step->action_label[lang],
               24, B_OUTLINE, A_HELP_LINK);
    button(u, 24, 396, 210, 60, a->help_outcome ? L(a, "其他问题", "Other issues") : L(a, "已解决", "Resolved"), 24,
           B_OUTLINE, a->help_outcome ? A_HELP_OTHER : A_HELP_FINISH);
    button(u, 246, 396, 210, 60,
           a->help_outcome     ? L(a, "返回", "Go back")
           : a->help_step == 2 ? L(a, "仍未解决", "Still blocked")
                               : L(a, "下一步", "Next"),
           24, B_PRIMARY, a->help_outcome ? A_HELP_FINISH : A_HELP_NEXT);
}
static void wifi_detail(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, a->snap.ssid, A_NONE);
    card(u, 24, 96, 432, 192, 20);
    char rssi[32];
    snprintf(rssi, sizeof(rssi), "%d dBm", (int)a->snap.rssi);
    const char *names[] = {L(a, "信号", "Signal"), L(a, "连接状态", "Connection"), L(a, "IP 地址", "IP address")};
    const char *values[] = {
        rssi, L(a, a->snap.wifi_connected ? "已连接" : "已断开", a->snap.wifi_connected ? "Connected" : "Disconnected"),
        a->snap.dev_ip[0] ? a->snap.dev_ip
        : a->snap.host_up ? L(a, "由电脑获取", "Assigned to computer")
                          : "—"};
    for (int i = 0; i < 3; i++) {
        single(u, 40, 96 + i * 64, 158, 64, 20, C_DIM, names[i], PA_LEFT);
        single(u, 205, 96 + i * 64, 235, 64, 22, C_INK, values[i], PA_RIGHT);
        if (i < 2)
            fill(u, 40, 159 + i * 64, 400, 1, OPQ(C_LANE_BORDER));
    }
    words(u, 32, 308, 416, 2, 20, C_DIM,
          L(a, "忘记后，再次连接需输入密码。", "Enter the password again after forgetting."));
    int w = a->snap.wifi_connected ? 432 : 210;
    button(u, 24, 396, w, 60, L(a, "忘记此网络", "Forget network"), 24, B_DANGER, A_FORGET);
    if (!a->snap.wifi_connected)
        button(u, 246, 396, 210, 60, L(a, "重新连接", "Reconnect"), 24, B_PRIMARY, A_RESCAN);
}

static void sheet(ui_t *u)
{
    usbd_app_t *a = u->a;
    const char *title_s = "", *body_s = "", *ok = L(a, "确认", "Confirm");
    char title_buf[96];
    bool usb_exit = a->sheet == SH_SWITCH || a->sheet == SH_USBOFF || a->sheet == SH_VIBE;
    bool storage_locked = usb_exit && ui_storage_locked(&a->snap);
    bool info = a->sheet == SH_AUDIO_DETAILS || a->sheet == SH_TRAFFIC || a->sheet == SH_DISPLAY_GUIDE ||
                a->sheet == SH_INPUT_OS || storage_locked;
    fill(u, 0, 0, 480, 480, ARGB(180, 0));
    hit(u, 0, 0, 480, 480, 0, K_SCRIM, A_SCRIM);
    if (a->sheet == SH_CAMERA_MORE) {
        bool enabled = a->pf.camera_control && a->snap.cam_module && !a->snap.camera_error;
        card(u, 24, 72, 432, 384, 24);
        single(u, 44, 88, 392, 40, 28, C_INK, L(a, "相机工具", "Camera tools"), PA_LEFT);
        static const char *const zh[] = {"移动", "红色", "绿色", "蓝色"};
        static const char *const en[] = {"Motion", "Red", "Green", "Blue"};
        static const uint32_t colors[] = {C_BRAND, 0xE96A60, 0x8AC38B, 0x7DA4E9};
        for (int i = 0; i < 4; i++) {
            int x = 44 + i * 100;
            bool active = a->snap.camera_analysis_mode == i + PCM_MOTION;
            rr(u, x, 144, 92, 59, 15, OPQ(active && enabled ? C_LANE_ON_BG : C_BLACK),
               OPQ(active && enabled ? C_BRAND : C_LANE_BORDER), 1);
            uint32_t ink = enabled ? (active ? C_BRAND : C_INK) : C_DIM;
            single(u, x + 4, 150, 84, 48, 24, ink, L(a, zh[i], en[i]), PA_CENTER);
            if (i && u->g)
                pg_circle(u->g, x + 46, 152, 2, OPQ(enabled ? colors[i] : C_DIM));
            if (active && u->g) {
                pg_capsule(u->g, x + 76, 151, x + 82, 157, 1, OPQ(ink));
                pg_capsule(u->g, x + 82, 151, x + 76, 157, 1, OPQ(ink));
            }
            if (enabled)
                hit(u, x, 144, 92, 59, 15, K_BUTTON, (action_t)(A_CAM_MOTION + i));
        }
        single(u, 44, 350, 392, 24, 20, C_DIM,
               L(a, enabled ? "仅影响实拍画面" : "相机暂不可用", enabled ? "Applies to Camera only" : "Camera unavailable"),
               PA_LEFT);
        for (int i = 0; i < 2; i++) {
            int y = 220 + i * 70;
            bool on = i ? a->snap.camera_flip : a->snap.camera_flash;
            rr(u, 44, y, 392, 59, 15, OPQ(on && enabled ? C_LANE_ON_BG : C_BLACK), OPQ(C_LANE_BORDER), 1);
            ui_icon(u, i ? "refresh" : "sun", 62, y + 16, 27, enabled && on ? C_BRAND : C_DIM);
            single(u, 105, y, 222, 59, 24, enabled ? C_INK : C_DIM,
                   L(a, i ? "翻转预览" : "补光", i ? "Flip preview" : "Light"), PA_LEFT);
            single(u, 331, y, 87, 59, 20, enabled && on ? C_BRAND : C_DIM,
                   L(a, !enabled ? "—" : on ? "开启" : "关闭", !enabled ? "—" : on ? "On" : "Off"),
                   PA_RIGHT);
            if (enabled)
                hit(u, 44, y, 392, 59, 15, K_BUTTON, i ? A_CAM_FLIP : A_CAM_FLASH);
        }
        button(u, 44, 380, 392, 60, L(a, "完成", "Done"), 24, B_PRIMARY, A_SH_CANCEL);
        return;
    }
    if (a->sheet == SH_INPUT_OS) {
        card(u, 24, 112, 432, 344, 24);
        single(u, 44, 130, 392, 40, 28, C_INK, L(a, "快捷键布局", "Shortcut layout"), PA_LEFT);
        single(u, 44, 175, 392, 28, 20, C_DIM, L(a, "仅影响键鼠快捷键。", "Only changes input shortcuts."), PA_LEFT);
        for (int i = 0; i < 2; i++) {
            int y = 220 + i * 72;
            rr(u, 44, y, 392, 64, 16, OPQ(a->os_win == (i == 1) ? C_LANE_ON_BG : C_BLACK),
               OPQ(a->os_win == (i == 1) ? C_BRAND : C_LANE_BORDER), 1);
            single(u, 64, y, 300, 64, 24, C_INK, i ? "Windows" : "Mac", PA_LEFT);
            if (a->os_win == (i == 1))
                ui_icon(u, "check", 391, y + 20, 24, C_BRAND);
            hit(u, 44, y, 392, 64, 16, K_BUTTON, (action_t)(i ? A_INPUT_WIN : A_INPUT_MAC));
        }
        button(u, 44, 380, 188, 60, L(a, "取消", "Cancel"), 24, B_OUTLINE, A_SH_CANCEL);
        button(u, 248, 380, 188, 60, L(a, "帮助", "Help"), 24, B_OUTLINE, A_INPUT_HELP);
        return;
    }
    if (a->sheet == SH_SWITCH) {
        snprintf(title_buf, sizeof(title_buf), L(a, "切换到%s？", "Switch to %s?"), mode_name(a, a->sheet_target));
        title_s = title_buf;
        body_s =
            L(a, "会停止当前 USB 功能，电脑随后重新连接。返回首页不会停止当前功能。",
              "This stops the current USB function. Your computer will reconnect. Returning Home keeps it running.");
        ok = L(a, "切换", "Switch");
    } else if (a->sheet == SH_VIBE) {
        title_s = L(a, "进入 Vibe Mode？", "Enter Vibe Mode?");
        body_s = L(a, "USB 功能会停止，用于设备维护与更新。", "USB functions stop for device maintenance and updates.");
        ok = L(a, "进入", "Enter");
    } else if (a->sheet == SH_USBOFF) {
        title_s = L(a, "暂停 USB 功能？", "Pause USB?");
        body_s =
            L(a, "电脑会断开当前功能。可在这里恢复 USB。", "Your computer will disconnect. You can resume USB here.");
        ok = L(a, "暂停", "Pause");
    } else if (a->sheet == SH_DISCARD_KEYS) {
        title_s = L(a, "放弃此次修改？", "Discard changes?");
        body_s = L(a, "保存前的按键与顺序会保留。", "Your saved keys and order will stay.");
        ok = L(a, "放弃", "Discard");
    } else if (a->sheet == SH_CLEAR) {
        title_s = L(a, "清空画板？", "Clear the drawing?");
        body_s = L(a, "当前笔画会被移除。", "The current strokes will be removed.");
        ok = L(a, "清空", "Clear");
    } else if (a->sheet == SH_FORGET) {
        title_s = L(a, "忘记这个网络？", "Forget this network?");
        body_s = L(a, "设备会断开 Wi-Fi，远程连接也会中断。可在设备上重新配网。",
                   "The device and remote link will disconnect. Reconnect using the device screen.");
        ok = L(a, "忘记", "Forget");
    } else if (a->sheet == SH_AUDIO_DETAILS) {
        title_s = L(a, "音频详情", "Audio details");
        body_s = L(a, "48 kHz · 16 bit\n单声道扬声器输出。音量由电脑控制，静音只作用于 PORT。",
                   "48 kHz · 16 bit\nMono speaker output. Adjust volume on your computer; mute affects PORT only.");
    } else if (a->sheet == SH_TRAFFIC) {
        title_s = L(a, "流量信息", "Traffic details");
        char rx[16], tx[16];
        format_rate(a->snap.rx_kbps, rx, sizeof(rx));
        format_rate(a->snap.tx_kbps, tx, sizeof(tx));
        bool valid = a->snap.wifi_connected && linked(a) && a->snap.host_up;
        snprintf(title_buf, sizeof(title_buf), "↓ %s Mbps   ↑ %s Mbps", valid ? rx : "—", valid ? tx : "—");
        body_s = title_buf;
    } else if (a->sheet == SH_DISPLAY_GUIDE) {
        title_s = L(a, "连接说明", "Connection guide");
        body_s =
            L(a,
              a->guide_win ? "安装乐鑫 IDD 显示驱动。\n在电脑显示设置中启用 ESP-Mosaico Display。\n接入 USB-C 数据线。"
                           : "在电脑上打开 PORT Display。\n允许录屏；触摸还需辅助功能。\n接入 USB-C 数据线。",
              a->guide_win
                  ? "Install the Espressif IDD driver.\nEnable ESP-Mosaico Display in display settings.\nConnect a "
                    "USB-C data cable."
                  : "Open PORT Display on your Mac.\nAllow screen recording and Accessibility for touch.\nConnect a "
                    "USB-C data cable.");
    }
    if (storage_locked) {
        title_s = L(a, "电脑暂不允许移除", "Drive locked by computer");
        body_s = L(a, "请关闭文件，并在电脑上推出 U 盘。电脑允许移除后再试。",
                      "Your computer has locked the drive. Close files and eject it on your computer, then try again.");
    } else if (usb_exit && ui_storage_active(&a->snap)) {
        body_s = L(a, "请先在电脑上推出 U 盘。继续操作可能使未保存的文件无法恢复。",
                      "Eject the drive on your computer first. Continuing may lose unsaved files.");
    }
    int top = a->sheet == SH_DISPLAY_GUIDE ? 72 : a->sheet == SH_TRAFFIC ? 196 : 224;
    card(u, 24, top, 432, 456 - top, 24);
    single(u, 44, top + 16, 392, 42, 28, C_INK, title_s, PA_LEFT);
    int by = top + 68;
    if (a->sheet == SH_DISPLAY_GUIDE) {
        for (int i = 0; i < 2; i++) {
            int x = 44 + i * 202;
            bool selected = a->guide_win == (i == 1);
            rr(u, x, top + 72, 190, 59, 15, OPQ(selected ? C_INK : C_BLACK), OPQ(C_LANE_BORDER), 1);
            single(u, x, top + 72, 190, 59, 24, selected ? C_BLACK : C_INK, i ? "Windows" : "macOS", PA_CENTER);
            hit(u, x, top + 72, 190, 59, 15, K_BUTTON, i ? A_GUIDE_WIN : A_GUIDE_MAC);
        }
        by = top + 145;
    }
    words(u, 44, by, 392, info ? 6 : 3, 20, C_DIM, body_s);
    if (a->sheet == SH_TRAFFIC)
        words(u, 44, by + 44, 392, 2, 20, C_DIM,
              L(a, "当前流量不代表外网一定可达。", "Traffic alone does not confirm internet access."));
    if (info)
        button(u, 44, 380, 392, 60, L(a, "完成", "Done"), 24, B_PRIMARY, A_SH_CANCEL);
    else {
        button(u, 44, 380, 188, 60, L(a, "取消", "Cancel"), 24, B_OUTLINE, A_SH_CANCEL);
        button(u, 248, 380, 188, 60, ok, 24, B_PRIMARY, A_SH_OK);
    }
}
void ui_draw_overlay(ui_t *u)
{
    if (u->a->sheet != SH_NONE)
        sheet(u);
}
void ui_draw_screen(ui_t *u)
{
    usbd_app_t *a = u->a;
    if (u->g)
        pg_fill(u->g, 0, 0, 480, 480, OPQ(C_BLACK));
    switch (a->page) {
    case P_HOME:
        home(u);
        break;
    case P_DISPLAY:
        display(u);
        break;
    case P_AUDIO:
        audio(u);
        break;
    case P_CAMERA:
        camera(u);
        break;
    case P_DRAW:
        draw(u);
        break;
    case P_INPUT:
        ui_page_input(u);
        break;
    case P_KEY_EDIT:
        ui_page_key_edit(u);
        break;
    case P_KEY_PICK:
        ui_page_key_pick(u);
        break;
    case P_NETWORK:
        network(u);
        break;
    case P_STORAGE:
        storage(u);
        break;
    case P_SETTINGS:
        settings(u);
        break;
    case P_LANGUAGE:
        language(u);
        break;
    case P_ABOUT:
        about(u);
        break;
    case P_SUPPORT:
        support(u);
        break;
    case P_HELP:
        help(u);
        break;
    case P_WIFI_DETAIL:
        wifi_detail(u);
        break;
    case P_WIFI:
    case P_WIFIPW:
        header(u, "Wi-Fi", A_NONE);
        single(u, 24, 210, 432, 40, 24, C_DIM, L(a, "Wi-Fi 界面不可用", "Wi-Fi UI unavailable"), PA_CENTER);
        break;
    default:
        break;
    }
    if (a->sheet != SH_NONE)
        sheet(u);
    if (a->pending_mode != PM_NONE) {
        fill(u, 0, 0, 480, 480, ARGB(244, C_BLACK));
        if (u->g)
            usbd_instrument(u->g, a->pending_mode, 176, 104, 128, C_INK, C_BRAND, a->now);
        char label_s[96];
        snprintf(label_s, sizeof(label_s), L(a, "正在切换到%s", "Switching to %s"), mode_name(a, a->pending_mode));
        single(u, 24, 274, 432, 44, 28, C_INK, label_s, PA_CENTER);
        single(u, 24, 325, 432, 30, 20, C_DIM, L(a, "电脑正在重新识别", "Your computer is reconnecting"), PA_CENTER);
        rr(u, 80, 384, 320, 4, 2, OPQ(C_LANE_BORDER), 0, 0);
        int progress = (int)(a->now - a->pending_ms) * 320 / 1100;
        if (progress > 320)
            progress = 320;
        rr(u, 80, 384, progress, 4, 2, OPQ(C_BRAND), 0, 0);
    }
}
void ui_refresh_hits(usbd_app_t *a)
{
    a->nhits = 0;
    if (a->pending_mode != PM_NONE)
        return;
    ui_t u = {a, NULL};
    ui_draw_screen(&u);
}
prect_t ui_anim_rect(usbd_app_t *a)
{
    if (a->frozen)
        return prect(0, 0, 0, 0);
    if (a->pending_mode != PM_NONE)
        return prect(80, 104, 320, 284);
    switch (a->page) {
    case P_HOME:
        return a->snap.mode != PM_STORAGE && ui_mode_busy(&a->snap) ? prect(292, 124, 136, 136) : prect(0, 0, 0, 0);
    case P_DISPLAY:
        return display_live(a) ? prect(0, 0, 480, 480) : prect(0, 0, 0, 0);
    case P_AUDIO:
        return a->snap.audio_playing && !a->snap.spk_muted ? prect(44, 266, 392, 38) : prect(0, 0, 0, 0);
    case P_CAMERA:
        if (a->camera_tab_anim) {
            if ((int32_t)(a->now - a->camera_tab_ms) >= 220)
                a->camera_tab_anim = false;
            return prect(24, 80, 432, 376);
        }
        if (!a->camera_sign && a->snap.cam_module && !a->snap.camera_error)
            return prect(24, 80, 432, 252);
        if (a->camera_sign && a->snap.sign == PSIGN_CLOCK)
            return prect(24, 80, 432, 207);
        return prect(0, 0, 0, 0);
    case P_NETWORK:
        return a->snap.wifi_saved && a->snap.wifi_connected && linked(a) && a->snap.host_up
                   ? prect(24, 111, 432, 272)
                   : prect(0, 0, 0, 0);
    case P_STORAGE:
        return ui_storage_active(&a->snap) ? prect(24, 274, 432, 84) : prect(0, 0, 0, 0);
    case P_WIFI_DETAIL:
        return prect(24, 96, 432, 192);
    default:
        return prect(0, 0, 0, 0);
    }
}
