// SPDX-License-Identifier: Apache-2.0
// Versioned input preferences. No USB state, credentials or transient edits.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define USBD_INPUT_PREFS_VERSION 1
#define USBD_INPUT_SLOTS 9
#define USBD_INPUT_ACTIONS 18

typedef struct {
    uint8_t version;
    uint8_t os_win;
    uint8_t tab_keys;
    uint8_t keys[USBD_INPUT_SLOTS];
} usbd_input_prefs_t;

void usbd_input_prefs_default(usbd_input_prefs_t *prefs);
bool usbd_input_prefs_valid(const usbd_input_prefs_t *prefs);
/* Invalid layouts fall back to default keys while retaining valid flags. */
void usbd_input_prefs_normalize(usbd_input_prefs_t *prefs);
bool usbd_input_keys_select(uint8_t keys[USBD_INPUT_SLOTS], int slot, int key);
bool usbd_input_keys_move(uint8_t keys[USBD_INPUT_SLOTS], int from, int to);

#ifdef __cplusplus
}
#endif
