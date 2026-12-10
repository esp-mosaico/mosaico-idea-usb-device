// SPDX-License-Identifier: Apache-2.0
// Live HID controls and a separate, transactional nine-key editor.
#include <math.h>
#include <string.h>

#include "usbd_ui_draw.h"
#include "usbd_input.h"

_Static_assert(sizeof(usbd_input_prefs_t) == 12, "Input preferences must remain a fixed-size record");
_Static_assert(PK__COUNT == USBD_INPUT_ACTIONS, "Preference action IDs must match the HID whitelist");

enum {
    T_EDIT,
    T_EDIT_TITLE,
    T_EDIT_HINT,
    T_PICK_TITLE,
    T_SWAP_HINT,
    T_OFFICE,
    T_MEDIA,
    T_SYSTEM,
    T_SAVE,
    T_DEFAULTS,
    T_READY,
    T_OFFLINE,
    T_SAVED,
    T_SAVED_OFFLINE,
    T_APPLIED,
    T_APPLIED_OFFLINE,
    T_SENT,
    T_PAD1,
    T_PAD2,
    T_PAD_READY,
    T_LEFT,
    T_RIGHT,
    T_TRACKPAD,
    T_KEYS,
    T__COUNT,
};
static const char *const k_text[2][T__COUNT] = {
    {"Edit keys",
     "Edit shortcuts",
     "Tap to replace · Drag to reorder",
     "Choose a shortcut",
     "An existing key swaps with this slot",
     "Office",
     "Media",
     "System",
     "Save",
     "Reset keys",
     "Press to send",
     "No computer",
     "Saved",
     "Saved · No computer",
     "Applied for now",
     "Applied · No computer",
     "Sent",
     "Tap to click · Hold to drag",
     "Two fingers: right click / scroll",
     "Ready for your touch",
     "Left click",
     "Right click",
     "Trackpad",
     "Shortcuts"},
    {"编辑按键",
     "编辑快捷键",
     "点按替换 · 拖动排序",
     "选择快捷键",
     "已在面板中的按键会交换位置",
     "办公",
     "媒体",
     "系统",
     "保存",
     "恢复默认",
     "按下即发送",
     "未连接电脑",
     "已保存",
     "已保存 · 未接电脑",
     "本次已应用",
     "本次生效 · 未接电脑",
     "已发送",
     "轻点单击 · 按住拖动",
     "双指轻点右键 · 双指滑动滚动",
     "触控板已就绪",
     "左键",
     "右键",
     "触控板",
     "快捷键"},
};
static const char *const k_key_text[2][USBD_INPUT_ACTIONS] = {
    {"Copy", "Paste", "Undo", "Vol −", "Vol +", "Mute", "Play", "Capture", "Lock", "Cut", "Redo", "Select all", "Save",
     "Find", "Switch app", "Enter", "Escape", "Backspace"},
    {"复制", "粘贴", "撤销", "音量 −", "音量 +", "静音", "播放", "截图", "锁屏", "剪切", "重做", "全选", "保存", "查找",
     "切换应用", "回车", "退出", "退格"},
};
static const char *const k_icons[USBD_INPUT_ACTIONS] = {
    "copy", "paste", "undo",      "volDown", "volUp", "muteKey",   "play",     "capture",   "lock",
    "cut",  "redo",  "selectAll", "save",    "find",  "switchApp", "enterKey", "escapeKey", "erase",
};
static const uint8_t k_defaults[USBD_INPUT_SLOTS] = {
    PK_COPY, PK_PASTE, PK_UNDO, PK_VOLDOWN, PK_VOLUP, PK_MUTE, PK_PLAY, PK_SHOT, PK_LOCK,
};
static const uint8_t k_groups[3][9] = {
    {PK_COPY, PK_PASTE, PK_CUT, PK_UNDO, PK_REDO, PK_SELECTALL, PK_SAVE, PK_FIND, PK_SWITCHAPP},
    {PK_VOLDOWN, PK_VOLUP, PK_MUTE, PK_PLAY},
    {PK_SHOT, PK_LOCK, PK_ENTER, PK_ESCAPE, PK_BACKSPACE},
};
static const uint8_t k_group_sizes[3] = {9, 4, 5};

static bool keys_valid(const uint8_t keys[USBD_INPUT_SLOTS])
{
    if (!keys) {
        return false;
    }
    uint32_t seen = 0;
    for (int i = 0; i < USBD_INPUT_SLOTS; i++) {
        if (keys[i] >= USBD_INPUT_ACTIONS || (seen & (1u << keys[i]))) {
            return false;
        }
        seen |= 1u << keys[i];
    }
    return true;
}

void usbd_input_prefs_default(usbd_input_prefs_t *prefs)
{
    if (prefs) {
        memset(prefs, 0, sizeof(*prefs));
        prefs->version = USBD_INPUT_PREFS_VERSION;
        memcpy(prefs->keys, k_defaults, sizeof(k_defaults));
    }
}

bool usbd_input_prefs_valid(const usbd_input_prefs_t *prefs)
{
    return prefs && prefs->version == USBD_INPUT_PREFS_VERSION && prefs->os_win <= 1 && prefs->tab_keys <= 1 &&
           keys_valid(prefs->keys);
}

void usbd_input_prefs_normalize(usbd_input_prefs_t *prefs)
{
    if (!prefs) {
        return;
    }
    if (prefs->version != USBD_INPUT_PREFS_VERSION) {
        usbd_input_prefs_default(prefs);
        return;
    }
    prefs->os_win = prefs->os_win == 1;
    prefs->tab_keys = prefs->tab_keys == 1;
    if (!keys_valid(prefs->keys)) {
        memcpy(prefs->keys, k_defaults, sizeof(k_defaults));
    }
}

bool usbd_input_keys_select(uint8_t keys[USBD_INPUT_SLOTS], int slot, int key)
{
    if (!keys_valid(keys) || slot < 0 || slot >= USBD_INPUT_SLOTS || key < 0 || key >= USBD_INPUT_ACTIONS) {
        return false;
    }
    for (int i = 0; i < USBD_INPUT_SLOTS; i++) {
        if (keys[i] == key) {
            uint8_t previous = keys[slot];
            keys[slot] = (uint8_t)key;
            keys[i] = previous;
            return true;
        }
    }
    keys[slot] = (uint8_t)key;
    return true;
}

bool usbd_input_keys_move(uint8_t keys[USBD_INPUT_SLOTS], int from, int to)
{
    if (!keys_valid(keys) || from < 0 || from >= USBD_INPUT_SLOTS || to < 0 || to >= USBD_INPUT_SLOTS) {
        return false;
    }
    uint8_t moved = keys[from];
    if (from < to) {
        memmove(keys + from, keys + from + 1, (size_t)(to - from));
    } else if (from > to) {
        memmove(keys + to + 1, keys + to, (size_t)(from - to));
    }
    keys[to] = moved;
    return true;
}

static const char *T(const usbd_app_t *a, int id)
{
    return k_text[a->lang == USBD_LANG_ZH][id];
}

static bool input_live(const usbd_app_t *a)
{
    return a->snap.mode == PM_INPUT && a->snap.link == PL_LINKED;
}

static bool persist(usbd_app_t *a)
{
    usbd_input_prefs_t p = {.version = USBD_INPUT_PREFS_VERSION, .os_win = a->os_win, .tab_keys = a->tab_keys};
    memcpy(p.keys, a->input.keys, sizeof(p.keys));
    a->input.save_attempted = true;
    a->input.storage_ok = a->pf.input_save && a->pf.input_save(a->pf.ctx, &p);
    return a->input.storage_ok;
}

void ui_input_init(usbd_app_t *a)
{
    usbd_input_prefs_t p;
    usbd_input_prefs_default(&p);
    if (a->pf.input_load) {
        a->pf.input_load(a->pf.ctx, &p);
    }
    usbd_input_prefs_normalize(&p);
    a->os_win = p.os_win;
    a->tab_keys = p.tab_keys;
    memset(&a->input, 0, sizeof(a->input));
    a->input.storage_ok = true;
    a->input.moved_slot = UINT8_MAX;
    memcpy(a->input.keys, p.keys, sizeof(p.keys));
    memcpy(a->input.draft, p.keys, sizeof(p.keys));
}

void ui_input_set_os(usbd_app_t *a, bool windows)
{
    if (a->os_win != windows) {
        a->os_win = windows;
        a->input.feedback = persist(a) ? 0 : 3;
        ui_invalidate(a);
    }
}

void ui_input_set_tab(usbd_app_t *a, bool keys)
{
    if (a->tab_keys != keys) {
        a->tab_keys = keys;
        a->page_ms = a->now;
        a->input.feedback = persist(a) ? 0 : 3;
        ui_invalidate(a);
    }
}

bool ui_input_dirty(const usbd_app_t *a)
{
    return a->input.editing && memcmp(a->input.keys, a->input.draft, USBD_INPUT_SLOTS) != 0;
}

usbd_key_t ui_input_slot_key(const usbd_app_t *a, int slot)
{
    return slot >= 0 && slot < USBD_INPUT_SLOTS && a->input.keys[slot] < PK__COUNT ? (usbd_key_t)a->input.keys[slot]
                                                                                   : PK__COUNT;
}

void ui_input_sent(usbd_app_t *a, usbd_key_t key)
{
    if ((unsigned)key < PK__COUNT) {
        a->input.sent_key = (uint8_t)key;
        a->input.sent_until = a->now + 700;
        a->input.feedback = 1;
        ui_invalidate(a);
    }
}

bool ui_input_tick(usbd_app_t *a, uint32_t now)
{
    bool redraw = false;
    if (a->input.feedback == 1 && (int32_t)(now - a->input.sent_until) >= 0) {
        a->input.feedback = 0;
        redraw = a->page == P_INPUT;
    }
    if (a->input.moved_slot != UINT8_MAX && (int32_t)(now - a->input.settle_until) >= 0) {
        a->input.moved_slot = UINT8_MAX;
        redraw |= a->page == P_KEY_EDIT;
    }
    if (redraw) {
        ui_invalidate(a);
    }
    return redraw;
}

void ui_input_drag_cancel(usbd_app_t *a)
{
    a->input.drag_active = a->input.dragging = false;
    a->input.drag_source = a->input.drag_target = UINT8_MAX;
}

void ui_input_discard(usbd_app_t *a)
{
    ui_input_drag_cancel(a);
    a->input.editing = false;
    memcpy(a->input.draft, a->input.keys, USBD_INPUT_SLOTS);
    a->input.moved_slot = UINT8_MAX;
    ui_open_page(a, P_INPUT);
}

bool ui_input_back(usbd_app_t *a)
{
    if (a->page == P_KEY_PICK) {
        ui_input_drag_cancel(a);
        ui_open_page(a, P_KEY_EDIT);
        return true;
    }
    if (a->page == P_KEY_EDIT) {
        ui_input_drag_cancel(a);
        if (ui_input_dirty(a)) {
            ui_show_sheet(a, SH_DISCARD_KEYS);
        } else {
            ui_input_discard(a);
        }
        return true;
    }
    return false;
}

static int key_group(int key)
{
    for (int g = 0; g < 3; g++) {
        for (int i = 0; i < k_group_sizes[g]; i++) {
            if (k_groups[g][i] == key) {
                return g;
            }
        }
    }
    return 0;
}

bool ui_input_action(usbd_app_t *a, uint16_t action)
{
    if (action == A_INPUT_MAC || action == A_INPUT_WIN) {
        ui_input_set_os(a, action == A_INPUT_WIN);
        a->sheet = SH_NONE;
        ui_invalidate(a);
        return true;
    }
    if (action == A_TAB_PAD || action == A_TAB_KEYS) {
        ui_input_set_tab(a, action == A_TAB_KEYS);
        return true;
    }
    if (action == A_INPUT_EDIT && a->page == P_INPUT) {
        memcpy(a->input.draft, a->input.keys, USBD_INPUT_SLOTS);
        a->input.editing = true;
        a->input.moved_slot = UINT8_MAX;
        a->input.feedback = 0;
        ui_open_page(a, P_KEY_EDIT);
        return true;
    }
    if (action >= A_INPUT_SLOT0 && action <= A_INPUT_SLOT8 && a->page == P_KEY_EDIT) {
        a->input.edit_slot = (uint8_t)(action - A_INPUT_SLOT0);
        a->input.group = (uint8_t)key_group(a->input.draft[a->input.edit_slot]);
        ui_open_page(a, P_KEY_PICK);
        return true;
    }
    if (action >= A_INPUT_CATEGORY0 && action <= A_INPUT_CATEGORY2 && a->page == P_KEY_PICK) {
        a->input.group = (uint8_t)(action - A_INPUT_CATEGORY0);
        ui_invalidate(a);
        return true;
    }
    if (action >= A_INPUT_PICK0 && action <= A_INPUT_PICK_LAST && a->page == P_KEY_PICK) {
        if (usbd_input_keys_select(a->input.draft, a->input.edit_slot, action - A_INPUT_PICK0)) {
            a->input.moved_slot = a->input.edit_slot;
            a->input.settle_until = a->now + 260;
            ui_open_page(a, P_KEY_EDIT);
        }
        return true;
    }
    if (action == A_INPUT_DEFAULTS && a->page == P_KEY_EDIT) {
        memcpy(a->input.draft, k_defaults, USBD_INPUT_SLOTS);
        a->input.moved_slot = UINT8_MAX;
        ui_invalidate(a);
        return true;
    }
    if (action == A_INPUT_SAVE && a->page == P_KEY_EDIT) {
        memcpy(a->input.keys, a->input.draft, USBD_INPUT_SLOTS);
        a->input.editing = false;
        a->input.feedback = persist(a) ? 2 : 3;
        ui_open_page(a, P_INPUT);
        return true;
    }
    return false;
}

static int edit_slot_at(int x, int y)
{
    for (int i = 0; i < USBD_INPUT_SLOTS; i++) {
        if (prect_hits(prect(24 + i % 3 * 147, 119 + i / 3 * 92, 137, 82), x, y)) {
            return i;
        }
    }
    return -1;
}

bool ui_input_drag_down(usbd_app_t *a, int x, int y)
{
    if (a->page != P_KEY_EDIT || a->sheet != SH_NONE) {
        return false;
    }
    int slot = edit_slot_at(x, y);
    if (slot < 0) {
        return false;
    }
    a->input.drag_active = true;
    a->input.dragging = false;
    a->input.drag_source = a->input.drag_target = (uint8_t)slot;
    a->input.drag_x0 = a->input.drag_x = (int16_t)x;
    a->input.drag_y0 = a->input.drag_y = (int16_t)y;
    a->input.drag_offset_x = (int16_t)(x - (24 + slot % 3 * 147));
    a->input.drag_offset_y = (int16_t)(y - (119 + slot / 3 * 92));
    a->pressed = (uint16_t)(A_INPUT_SLOT0 + slot);
    ui_invalidate(a);
    return true;
}

bool ui_input_drag_move(usbd_app_t *a, int x, int y)
{
    if (!a->input.drag_active) {
        return false;
    }
    a->input.drag_x = (int16_t)(x < 0 ? 0 : x > PG_W ? PG_W : x);
    a->input.drag_y = (int16_t)(y < 0 ? 0 : y > PG_H ? PG_H : y);
    int64_t dx = (int64_t)x - a->input.drag_x0, dy = (int64_t)y - a->input.drag_y0;
    if (dx < -10 || dx > 10 || dy < -10 || dy > 10 || dx * dx + dy * dy > 100) {
        a->input.dragging = true;
    }
    int target = edit_slot_at(x, y);
    a->input.drag_target = target < 0 ? UINT8_MAX : (uint8_t)target;
    ui_invalidate(a);
    return true;
}

bool ui_input_drag_up(usbd_app_t *a, int x, int y)
{
    if (!a->input.drag_active) {
        return false;
    }
    bool dragged = a->input.dragging;
    int source = a->input.drag_source, target = edit_slot_at(x, y);
    a->pressed = A_NONE;
    ui_input_drag_cancel(a);
    if (a->page != P_KEY_EDIT) {
        return true;
    }
    if (dragged) {
        if (target >= 0 && target != source && usbd_input_keys_move(a->input.draft, source, target)) {
            a->input.moved_slot = (uint8_t)target;
            a->input.settle_until = a->now + 260;
        }
        ui_invalidate(a);
    } else if (target == source) {
        ui_input_action(a, (uint16_t)(A_INPUT_SLOT0 + source));
    } else {
        ui_invalidate(a);
    }
    return true;
}

static void caption(ui_t *u, int x, int y, int w, const char *s, uint32_t color)
{
    char cut[96];
    prun_t p = fit(title(24, color, s, 0), w, cut, sizeof(cut));
    text(u, x, y, w, 30, PA_CENTER, &p, 1);
}

static void input_header(ui_t *u)
{
    usbd_app_t *a = u->a;
    back_button(u);
    rr(u, 84, 16, 298, 59, 18, 0, OPQ(C_LANE_BORDER), 1);
    int selected = a->tab_keys ? 1 : 0;
    rr(u, 88 + selected * 146, 20, 140, 51, 13, OPQ(C_INK), 0, 0);
    for (int i = 0; i < 2; i++) {
        TX(u, 88 + i * 146, 20, 140, 51, PA_CENTER,
           title(22, selected == i ? C_BLACK : C_INK, T(a, i ? T_KEYS : T_TRACKPAD), 0));
        hit(u, 86 + i * 146, 16, 145, 59, 15, K_HEADER, i ? A_TAB_KEYS : A_TAB_PAD);
    }
    rr(u, 390, 20, 66, 48, 14, 0, OPQ(C_LANE_BORDER), 1);
    TX(u, 392, 20, 45, 48, PA_CENTER, body(C_INK, a->os_win ? "Win" : "Mac", 0));
    ui_icon(u, "down", 438, 36, 15, C_DIM);
    hit(u, 390, 20, 66, 48, 14, K_HEADER, A_OS);
}

static void feedback(ui_t *u, int x, int y, int w)
{
    usbd_app_t *a = u->a;
    int id = input_live(a) ? a->tab_keys ? T_READY : T_PAD_READY : T_OFFLINE;
    if (a->input.feedback == 2) {
        id = input_live(a) ? T_SAVED : T_SAVED_OFFLINE;
    } else if (a->input.feedback == 3) {
        id = input_live(a) ? T_APPLIED : T_APPLIED_OFFLINE;
    }
    char sent[96];
    const char *message = T(a, id);
    if (a->input.feedback == 1 && input_live(a) && a->input.sent_key < USBD_INPUT_ACTIONS) {
        snprintf(sent, sizeof(sent), "%s · %s", T(a, T_SENT), k_key_text[a->lang == USBD_LANG_ZH][a->input.sent_key]);
        message = sent;
    }
    prun_t p = body(C_DIM, message, 0);
    char cut[96];
    p = fit(p, w, cut, sizeof(cut));
    text(u, x, y, w, 28, PA_CENTER, &p, 1);
}

void ui_page_input(ui_t *u)
{
    usbd_app_t *a = u->a;
    bool live = input_live(a);
    input_header(u);
    if (!a->tab_keys) {
        rr(u, 24, 80, 432, 264, 26, OPQ(C_PAD_BG), OPQ(C_LANE_BORDER), 1);
        if (u->g) {
            for (int row = 0; row < 12; row++) {
                for (int col = 0; col < 20; col++) {
                    pg_circle(u->g, 49 + col * 20, 100 + row * 20, 0.7f, OPQ(C_PAD_DOT));
                }
            }
            for (int i = 0; i < a->trail_n; i++) {
                pg_circle(u->g, a->trail_x[i], a->trail_y[i], 2 + i, ARGB(50 + i * 28, C_BRAND));
            }
            if (a->pad_touch || a->scenario_ring) {
                pg_ring(u->g, a->x, a->y, 23, 2, OPQ(C_BRAND));
                pg_circle(u->g, a->x, a->y, 7, OPQ(C_BRAND));
            }
        }
        ui_icon(u, "touch", 220, 151, 40, C_DIM);
        TX(u, 40, 246, 400, 30, PA_CENTER, body(C_DIM, T(a, T_PAD1), 0));
        TX(u, 40, 277, 400, 30, PA_CENTER, body(C_DIM, T(a, T_PAD2), 0));
        if (live) {
            hit(u, 24, 80, 432, 264, 26, K_SURFACE, A_SURF_PAD);
        }
        for (int i = 0; i < 2; i++) {
            int x = 24 + i * 222;
            rr(u, x, 356, 210, 60, 18, OPQ(C_LANE_BG), OPQ(C_LANE_BORDER), 1);
            ui_icon(u, i ? "rightMouse" : "leftMouse", x + 23, 372, 28, live ? C_INK : C_FAINT);
            TX(u, x + 50, 356, 145, 60, PA_CENTER, title(24, live ? C_INK : C_FAINT, T(a, i ? T_RIGHT : T_LEFT), 0));
            if (live) {
                hit(u, x, 356, 210, 60, 18, K_BUTTON, i ? A_RIGHT : A_LEFT);
            }
        }
        feedback(u, 24, 428, 432);
        return;
    }
    for (int i = 0; i < USBD_INPUT_SLOTS; i++) {
        int key = a->input.keys[i], x = 24 + i % 3 * 147, y = 80 + i / 3 * 105;
        bool active = live && (a->held_key == A_KEY0 + i || (a->input.feedback == 1 && a->input.sent_key == key));
        uint32_t ink = active ? C_BLACK : live ? C_INK : C_FAINT;
        rr(u, x, y, 137, 95, 21, OPQ(active ? C_BRAND : C_LANE_BG), OPQ(active ? C_BRAND : C_LANE_BORDER), 1);
        ui_icon(u, k_icons[key], x + 54, y + 16, 28, ink);
        caption(u, x + 6, y + 51, 125, k_key_text[a->lang == USBD_LANG_ZH][key], ink);
        if (live) {
            hit(u, x, y, 137, 95, 21, K_KEY, (action_t)(A_KEY0 + i));
        }
    }
    rr(u, 24, 396, 188, 60, 18, 0, OPQ(C_LANE_BORDER), 1);
    ui_icon(u, "pen", 39, 414, 24, C_INK);
    TX(u, 67, 396, 135, 60, PA_CENTER, title(24, C_INK, T(a, T_EDIT), 0));
    hit(u, 24, 396, 188, 60, 18, K_BUTTON, (action_t)A_INPUT_EDIT);
    feedback(u, 216, 412, 240);
}

static void editor_card(ui_t *u, int x, int y, int key, bool dim, bool marked, bool ghost)
{
    uint32_t ink = dim ? C_FAINT : C_INK;
    rr(u, x, y, 137, 82, 21, OPQ(ghost ? C_LANE_ON_BG : C_LANE_BG), OPQ(marked ? C_BRAND : C_LANE_BORDER),
       marked ? 2 : 1);
    ui_icon(u, k_icons[key], x + 55, y + 10, 27, ink);
    caption(u, x + 6, y + 42, 125, k_key_text[u->a->lang == USBD_LANG_ZH][key], ink);
    if (!ghost) {
        ui_icon(u, "grip", x + 113, y + 7, 17, C_DIM);
    }
}

void ui_page_key_edit(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, T(a, T_EDIT_TITLE), A_NONE);
    TX(u, 24, 80, 432, 27, PA_LEFT, body(C_DIM, T(a, T_EDIT_HINT), 0));
    for (int i = 0; i < USBD_INPUT_SLOTS; i++) {
        int x = 24 + i % 3 * 147, y = 119 + i / 3 * 92;
        bool dim = a->input.dragging && a->input.drag_source == i;
        bool marked = a->input.dragging ? a->input.drag_target == i : a->input.moved_slot == i;
        editor_card(u, x, y, a->input.draft[i], dim, marked, false);
        hit(u, x, y, 137, 82, 21, K_BUTTON, (action_t)(A_INPUT_SLOT0 + i));
    }
    bool defaults = memcmp(a->input.draft, k_defaults, USBD_INPUT_SLOTS) == 0;
    rr(u, 24, 396, 210, 60, 18, 0, OPQ(defaults ? C_LANE_BORDER : C_OUTLINE), 1);
    TX(u, 24, 396, 210, 60, PA_CENTER, title(24, defaults ? C_FAINT : C_INK, T(a, T_DEFAULTS), 0));
    if (!defaults) {
        hit(u, 24, 396, 210, 60, 18, K_BUTTON, (action_t)A_INPUT_DEFAULTS);
    }
    button(u, 246, 396, 210, 60, T(a, T_SAVE), 24, B_PRIMARY, (action_t)A_INPUT_SAVE);
    if (a->input.dragging && a->input.drag_source < USBD_INPUT_SLOTS) {
        int x = a->input.drag_x - a->input.drag_offset_x, y = a->input.drag_y - a->input.drag_offset_y;
        x = x < 24 ? 24 : x > 319 ? 319 : x;
        y = y < 80 ? 80 : y > 374 ? 374 : y;
        editor_card(u, x, y, a->input.draft[a->input.drag_source], false, true, true);
    }
}

void ui_page_key_pick(ui_t *u)
{
    usbd_app_t *a = u->a;
    header(u, T(a, T_PICK_TITLE), A_NONE);
    rr(u, 24, 80, 432, 69, 18, 0, OPQ(C_LANE_BORDER), 1);
    for (int i = 0; i < 3; i++) {
        bool on = a->input.group == i;
        rr(u, 28 + i * 142, 85, 138, 59, 13, on ? OPQ(C_INK) : 0, 0, 0);
        TX(u, 28 + i * 142, 85, 138, 59, PA_CENTER, title(24, on ? C_BLACK : C_INK, T(a, T_OFFICE + i), 0));
        hit(u, 28 + i * 142, 85, 138, 59, 13, K_BUTTON, (action_t)(A_INPUT_CATEGORY0 + i));
    }
    TX(u, 24, 161, 432, 27, PA_LEFT, body(C_DIM, T(a, T_SWAP_HINT), 0));
    for (int i = 0; i < k_group_sizes[a->input.group]; i++) {
        int key = k_groups[a->input.group][i], x = 24 + i % 3 * 147, y = 200 + i / 3 * 85;
        bool on = a->input.draft[a->input.edit_slot] == key;
        rr(u, x, y, 138, 77, 19, OPQ(on ? C_LANE_ON_BG : C_LANE_BG), OPQ(on ? C_BRAND : C_LANE_BORDER), 1);
        ui_icon(u, k_icons[key], x + 56, y + 8, 26, on ? C_BRAND : C_INK);
        caption(u, x + 5, y + 39, 128, k_key_text[a->lang == USBD_LANG_ZH][key], on ? C_BRAND : C_INK);
        hit(u, x, y, 138, 77, 19, K_BUTTON, (action_t)(A_INPUT_PICK0 + key));
    }
}
