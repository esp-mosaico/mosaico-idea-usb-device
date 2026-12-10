// SPDX-License-Identifier: Apache-2.0
// INPUT mode HID: keyboard, mouse and consumer (media) reports on one
// interface. UI calls queue reports; the USB task sends them when the
// endpoint is free. When the queue fills, retain each report type's latest
// state so a stalled host can still receive releases. Mouse motion is
// accumulated and sent in chunks of at most +/-127.
#include <string.h>

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "usbx_priv.h"

static const char *TAG = "usbx_hid";

#define QUEUE_LEN 32

typedef struct {
    uint8_t id;
    uint8_t len;
    uint8_t data[8];
} report_t;

static struct {
    QueueHandle_t q;
    portMUX_TYPE mux;
    report_t pending[USBX_RID_CONSUMER];
    unsigned pending_count;
    uint32_t epoch;
    bool accepting;
    int32_t dx, dy, wheel;
    uint8_t buttons, sent_buttons;
    bool motion;
} h = {.mux = portMUX_INITIALIZER_UNLOCKED};

esp_err_t usbx_hid_init(void)
{
    h.q = xQueueCreate(QUEUE_LEN, sizeof(report_t));
    ESP_RETURN_ON_FALSE(h.q, ESP_ERR_NO_MEM, TAG, "queue");
    return ESP_OK;
}

void usbx_hid_init_abort(void)
{
    if (h.q) vQueueDelete(h.q);
    h.q = NULL;
}

void usbx_hid_reset(void)
{
    usbx_hid_bus_reset();
    if (h.q) {
        xQueueReset(h.q);
    }
}

void usbx_hid_bus_reset(void)
{
    /* The real reset hook may run in the DCD ISR. Close admission before the
     * owner resets TinyUSB; queue cleanup stays in task context. */
    portENTER_CRITICAL_SAFE(&h.mux);
    ++h.epoch;
    h.accepting = false;
    h.pending_count = 0;
    h.dx = h.dy = h.wheel = 0;
    h.buttons = h.sent_buttons = 0;
    h.motion = false;
    portEXIT_CRITICAL_SAFE(&h.mux);
}

void usbx_hid_mount(void)
{
    /* SET_CONFIGURATION precedes new host input. A real bus reset does not
     * call tud_umount_cb, so clear its old queue before opening admission. */
    usbx_hid_reset();
    taskENTER_CRITICAL(&h.mux);
    h.accepting = h.q && g_usbx_desc_mode == USBX_INPUT;
    taskEXIT_CRITICAL(&h.mux);
}

static void push_locked(uint8_t id, const uint8_t *data, uint8_t len)
{
    report_t r = {.id = id, .len = len};
    memcpy(r.data, data, len);
    /* While overflow is pending, keep newer reports out of the FIFO so
     * they cannot overtake an older state of the same report type. */
    if (!h.pending_count && xQueueSend(h.q, &r, 0) == pdTRUE) return;
    unsigned i = 0;
    while (i < h.pending_count && h.pending[i].id != id) ++i;
    h.pending[i] = r;
    if (i == h.pending_count) ++h.pending_count;
}

static bool pop_locked(report_t *r)
{
    if (xQueueReceive(h.q, r, 0) == pdTRUE) return true;
    if (!h.pending_count) return false;
    *r = h.pending[0];
    --h.pending_count;
    memmove(h.pending, &h.pending[1], h.pending_count * sizeof(*r));
    return true;
}

static void push(uint32_t epoch, uint8_t id, const uint8_t *data, uint8_t len)
{
    taskENTER_CRITICAL(&h.mux);
    if (h.accepting && epoch == h.epoch && g_usbx_desc_mode == USBX_INPUT)
        push_locked(id, data, len);
    taskEXIT_CRITICAL(&h.mux);
}

static int8_t take(int32_t *acc)
{
    int32_t v = *acc < -127 ? -127 : *acc > 127 ? 127 : *acc;
    *acc -= v;
    return (int8_t)v;
}

void usbx_hid_poll(void)
{
    if (g_usbx_desc_mode != USBX_INPUT || !tud_mounted()) {
        return;
    }
    if (tud_suspended()) {
        taskENTER_CRITICAL(&h.mux);
        bool due = h.accepting &&
                   (h.pending_count || uxQueueMessagesWaiting(h.q) || h.motion || h.buttons != h.sent_buttons);
        taskEXIT_CRITICAL(&h.mux);
        if (due) {
            tud_remote_wakeup();
        }
        return;
    }
    if (!tud_hid_ready()) {
        return;
    }
    report_t r;
    taskENTER_CRITICAL(&h.mux);
    if (!h.accepting) {
        taskEXIT_CRITICAL(&h.mux);
        return;
    }
    if (pop_locked(&r)) {
        taskEXIT_CRITICAL(&h.mux);
        tud_hid_report(r.id, r.data, r.len);
        return;
    }
    bool due = h.motion || h.buttons != h.sent_buttons;
    int8_t x = 0, y = 0, w = 0;
    uint8_t b = h.buttons;
    if (due) {
        x = take(&h.dx);
        y = take(&h.dy);
        w = take(&h.wheel);
        h.motion = h.dx || h.dy || h.wheel;
        h.sent_buttons = b;
    }
    taskEXIT_CRITICAL(&h.mux);
    if (due) {
        tud_hid_mouse_report(USBX_RID_MOUSE, b, x, y, w, 0);
    }
}

/* A tap presses and releases within one poll, so a button change is queued
 * as its own report, behind the motion made before it. */
void usbx_hid_mouse(int dx, int dy, int wheel, uint8_t buttons)
{
    buttons &= 0x03;
    taskENTER_CRITICAL(&h.mux);
    if (!h.accepting || g_usbx_desc_mode != USBX_INPUT) {
        taskEXIT_CRITICAL(&h.mux);
        return;
    }
    h.dx += dx;
    h.dy += dy;
    h.wheel += wheel;
    h.motion = h.motion || dx || dy || wheel;
    if (buttons != h.buttons) {
        /* Drain motion with its original button state. At most one FIFO's
         * worth fits; during overflow prioritize the final button state. */
        while (!h.pending_count && (h.dx || h.dy || h.wheel)) {
            hid_mouse_report_t before = {
                .buttons = h.buttons, .x = take(&h.dx), .y = take(&h.dy), .wheel = take(&h.wheel),
            };
            push_locked(USBX_RID_MOUSE, (const uint8_t *)&before, sizeof(before));
        }
        h.dx = h.dy = h.wheel = 0;
        h.motion = false;
        h.buttons = h.sent_buttons = buttons;
        hid_mouse_report_t now = {.buttons = buttons};
        push_locked(USBX_RID_MOUSE, (const uint8_t *)&now, sizeof(now));
    }
    taskEXIT_CRITICAL(&h.mux);
}

/* Key -> (modifier, keycode) for macOS and Windows, or a consumer usage. */
typedef struct {
    uint8_t mod_mac, key_mac, mod_win, key_win;
    uint16_t consumer;
} keymap_t;

static const keymap_t k_keys[USBX_KEY__COUNT] = {
    [USBX_KEY_COPY] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_C, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_C, 0},
    [USBX_KEY_PASTE] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_V, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_V, 0},
    [USBX_KEY_UNDO] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_Z, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_Z, 0},
    [USBX_KEY_VOLDOWN] = {0, 0, 0, 0, HID_USAGE_CONSUMER_VOLUME_DECREMENT},
    [USBX_KEY_VOLUP] = {0, 0, 0, 0, HID_USAGE_CONSUMER_VOLUME_INCREMENT},
    [USBX_KEY_MUTE] = {0, 0, 0, 0, HID_USAGE_CONSUMER_MUTE},
    [USBX_KEY_PLAY] = {0, 0, 0, 0, HID_USAGE_CONSUMER_PLAY_PAUSE},
    /* macOS: Cmd+Shift+4 area screenshot; Windows: Win+Shift+S snipping tool */
    [USBX_KEY_SHOT] = {KEYBOARD_MODIFIER_LEFTGUI | KEYBOARD_MODIFIER_LEFTSHIFT, HID_KEY_4,
                       KEYBOARD_MODIFIER_LEFTGUI | KEYBOARD_MODIFIER_LEFTSHIFT, HID_KEY_S, 0},
    /* macOS: Ctrl+Cmd+Q lock screen; Windows: Win+L */
    [USBX_KEY_LOCK] = {KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_Q, KEYBOARD_MODIFIER_LEFTGUI,
                       HID_KEY_L, 0},
    [USBX_KEY_CUT] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_X, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_X, 0},
    [USBX_KEY_REDO] = {KEYBOARD_MODIFIER_LEFTGUI | KEYBOARD_MODIFIER_LEFTSHIFT, HID_KEY_Z, KEYBOARD_MODIFIER_LEFTCTRL,
                       HID_KEY_Y, 0},
    [USBX_KEY_SELECTALL] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_A, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_A, 0},
    [USBX_KEY_SAVE] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_S, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_S, 0},
    [USBX_KEY_FIND] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_F, KEYBOARD_MODIFIER_LEFTCTRL, HID_KEY_F, 0},
    [USBX_KEY_SWITCHAPP] = {KEYBOARD_MODIFIER_LEFTGUI, HID_KEY_TAB, KEYBOARD_MODIFIER_LEFTALT, HID_KEY_TAB, 0},
    [USBX_KEY_ENTER] = {0, HID_KEY_ENTER, 0, HID_KEY_ENTER, 0},
    [USBX_KEY_ESCAPE] = {0, HID_KEY_ESCAPE, 0, HID_KEY_ESCAPE, 0},
    [USBX_KEY_BACKSPACE] = {0, HID_KEY_BACKSPACE, 0, HID_KEY_BACKSPACE, 0},
};

void usbx_hid_key(usbx_key_t key, bool mac, bool down)
{
    taskENTER_CRITICAL(&h.mux);
    bool accepting = h.accepting;
    uint32_t epoch = h.epoch;
    taskEXIT_CRITICAL(&h.mux);
    if (!accepting || (unsigned)key >= USBX_KEY__COUNT) {
        return;
    }
    const keymap_t *k = &k_keys[key];
    if (k->consumer) {
        uint16_t usage = down ? k->consumer : 0;
        push(epoch, USBX_RID_CONSUMER, (const uint8_t *)&usage, sizeof(usage));
        return;
    }
    uint8_t report[8] = {0};
    if (down) {
        report[0] = mac ? k->mod_mac : k->mod_win;
        report[2] = mac ? k->key_mac : k->key_win;
    }
    push(epoch, USBX_RID_KEYBOARD, report, sizeof(report));
}

/* ---- required HID callbacks ---------------------------------------------- */
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen)
{
    (void)instance;
    (void)report_type;
    /* Windows asks the touchscreen how many contacts it reports. */
    if (g_usbx_desc_mode == USBX_DISPLAY && report_id == USBX_RID_TOUCH_MAX && buffer && reqlen >= 1) {
        buffer[0] = USBX_TOUCH_POINTS;
        return 1;
    }
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize)
{
    /* Keyboard LED state from the host; nothing to show. */
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}
