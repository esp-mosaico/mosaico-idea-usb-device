// SPDX-License-Identifier: Apache-2.0
// Reusable ESP-Mosaico board services: AI and Boot keys, 10 ms haptic motor
// pulse, panel brightness, Vibe Mode shared defaults inheritance, MAC-derived
// device name, and change-checked NVS preference persistence.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "usbd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*usbd_board_key_cb_t)(void *ctx);
typedef void (*usbd_board_hold_cb_t)(bool down, void *ctx);

typedef struct {
    const char *nvs_namespace;  /* 1..15 chars, default "port" */
    uint8_t default_brightness; /* 1..100 when unset in NVS (0 = default 70) */
    uint16_t haptic_ms;         /* motor pulse duration ms (0 = default 10) */
    usbd_board_key_cb_t ai_short_press;
    usbd_board_hold_cb_t boot_key;
    void *ctx;
} usbd_board_config_t;

/* Configurable entry point for reusable projects; NULL applies defaults. */
esp_err_t usbd_board_init_with_config(const usbd_board_config_t *cfg);
/* Both callbacks run in the button timer task (uses default "port" NVS namespace). */
esp_err_t usbd_board_init(usbd_board_key_cb_t ai_short_press, usbd_board_hold_cb_t boot_key, void *ctx);
void usbd_board_haptic(void);
void usbd_board_set_brightness(uint8_t percent);
uint8_t usbd_board_brightness(void);
usbd_lang_t usbd_board_lang(void);
void usbd_board_save_lang(usbd_lang_t lang);
/* Last USB function the user chose (usbd_mode_t value, default AUDIO). */
int usbd_board_mode(void);
void usbd_board_save_mode(int mode);
/* CAM 2 sign picked last (default ON AIR). */
usbd_sign_t usbd_board_sign(void);
void usbd_board_save_sign(usbd_sign_t sign);
/* Generic u8 and fixed-size blob persistence in the configured NVS namespace.
 * Save helpers skip Flash writes when the stored value already matches. */
bool usbd_board_u8_load(const char *key, uint8_t *out, uint8_t fallback);
bool usbd_board_u8_save(const char *key, uint8_t value);
bool usbd_board_blob_load(const char *key, void *out, size_t size);
bool usbd_board_blob_save(const char *key, const void *data, size_t size);
/* "<prefix>-XXXX" from the factory MAC (e.g. "PORT-1778"). */
void usbd_board_device_name_prefix(const char *prefix, char *out, size_t cap);
void usbd_board_device_name(char *out, size_t cap);

#ifdef __cplusplus
}
#endif
