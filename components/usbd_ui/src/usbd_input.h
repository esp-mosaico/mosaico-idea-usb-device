// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "usbd_ui.h"

enum {
    A_INPUT_MAC = 4096,
    A_INPUT_WIN,
    A_INPUT_EDIT = 4100,
    A_INPUT_SAVE,
    A_INPUT_DEFAULTS,
    A_INPUT_SLOT0 = 4110,
    A_INPUT_SLOT8 = A_INPUT_SLOT0 + 8,
    A_INPUT_CATEGORY0 = 4120,
    A_INPUT_CATEGORY2 = A_INPUT_CATEGORY0 + 2,
    A_INPUT_PICK0 = 4140,
    A_INPUT_PICK_LAST = A_INPUT_PICK0 + USBD_INPUT_ACTIONS - 1,
};

typedef struct {
    uint8_t keys[USBD_INPUT_SLOTS], draft[USBD_INPUT_SLOTS];
    uint8_t edit_slot, group, moved_slot;
    bool editing, storage_ok, save_attempted;
    uint8_t feedback, sent_key;
    uint32_t sent_until, settle_until;
    bool drag_active, dragging;
    uint8_t drag_source, drag_target;
    int16_t drag_x0, drag_y0, drag_x, drag_y, drag_offset_x, drag_offset_y;
} usbd_input_state_t;

void ui_input_init(usbd_app_t *a);
bool ui_input_action(usbd_app_t *a, uint16_t action);
bool ui_input_back(usbd_app_t *a);
void ui_input_discard(usbd_app_t *a);
void ui_input_set_os(usbd_app_t *a, bool windows);
void ui_input_set_tab(usbd_app_t *a, bool keys);
bool ui_input_dirty(const usbd_app_t *a);
usbd_key_t ui_input_slot_key(const usbd_app_t *a, int slot);
void ui_input_sent(usbd_app_t *a, usbd_key_t key);
bool ui_input_tick(usbd_app_t *a, uint32_t now);
/* Call after the page-change guard and before generic tap cancellation. The
 * caller owns a->down; a consumed editor contact never enters the HID path. */
bool ui_input_drag_down(usbd_app_t *a, int x, int y);
bool ui_input_drag_move(usbd_app_t *a, int x, int y);
bool ui_input_drag_up(usbd_app_t *a, int x, int y);
void ui_input_drag_cancel(usbd_app_t *a);
