// SPDX-License-Identifier: Apache-2.0
#include "usbd_board.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/esp_mosaico.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "mosaico_shared.h"
#include "nvs.h"

static const char *TAG = "usbd_board";

#define DEFAULT_NVS_NS "port"
#define DEFAULT_HAPTIC_MS 10U
#define DEFAULT_BRIGHTNESS 70U

static struct {
    esp_timer_handle_t motor_off;
    bool motor_ok, haptics_on;
    uint8_t brightness;
    uint16_t haptic_ms;
    char nvs_ns[16];
    usbd_lang_t lang;
    usbd_board_key_cb_t ai_cb;
    usbd_board_hold_cb_t boot_cb;
    void *key_ctx;
} s = {.haptic_ms = DEFAULT_HAPTIC_MS, .nvs_ns = DEFAULT_NVS_NS};

static const char *active_ns(void)
{
    return s.nvs_ns[0] ? s.nvs_ns : DEFAULT_NVS_NS;
}

static void motor_off(void *arg)
{
    (void)arg;
    bsp_motor_set(false);
}

void usbd_board_haptic(void)
{
    if (!s.motor_ok || !s.haptics_on) {
        return;
    }
    uint32_t ms = s.haptic_ms ? s.haptic_ms : DEFAULT_HAPTIC_MS;
    bsp_motor_set(true);
    esp_timer_stop(s.motor_off);
    esp_timer_start_once(s.motor_off, (uint64_t)ms * 1000U);
}

static esp_err_t nvs_get_u8_or(const char *key, uint8_t *out, uint8_t fallback)
{
    nvs_handle_t h;
    *out = fallback;
    esp_err_t err = nvs_open(active_ns(), NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_get_u8(h, key, out);
    nvs_close(h);
    if (err != ESP_OK) {
        *out = fallback;
    }
    return err;
}

static bool nvs_put_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(active_ns(), NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return false;
    }
    uint8_t prev = 0;
    if (nvs_get_u8(h, key, &prev) == ESP_OK && prev == v) {
        nvs_close(h);
        return true;
    }
    err = nvs_set_u8(h, key, v);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err == ESP_OK;
}

bool usbd_board_u8_load(const char *key, uint8_t *out, uint8_t fallback)
{
    if (!key || !out) {
        return false;
    }
    return nvs_get_u8_or(key, out, fallback) == ESP_OK;
}

bool usbd_board_u8_save(const char *key, uint8_t value)
{
    if (!key) {
        return false;
    }
    return nvs_put_u8(key, value);
}

void usbd_board_set_brightness(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    if (percent == s.brightness) {
        return;
    }
    s.brightness = percent;
    bsp_display_brightness_set(percent);
    nvs_put_u8("bright", percent);
}

uint8_t usbd_board_brightness(void)
{
    return s.brightness;
}

usbd_lang_t usbd_board_lang(void)
{
    return s.lang;
}

void usbd_board_save_lang(usbd_lang_t lang)
{
    s.lang = lang;
    nvs_put_u8("lang", (uint8_t)lang);
}

int usbd_board_mode(void)
{
    uint8_t v;
    nvs_get_u8_or("mode", &v, (uint8_t)PM_AUDIO);
    return v < PM__COUNT ? (int)v : (int)PM_AUDIO;
}

void usbd_board_save_mode(int mode)
{
    /* Written only when the user switches, never while audio streams. */
    if (mode >= 0 && mode < PM__COUNT) {
        nvs_put_u8("mode", (uint8_t)mode);
    }
}

usbd_sign_t usbd_board_sign(void)
{
    uint8_t v;
    nvs_get_u8_or("sign", &v, (uint8_t)PSIGN_ONAIR);
    return v < PSIGN__COUNT ? (usbd_sign_t)v : PSIGN_ONAIR;
}

void usbd_board_save_sign(usbd_sign_t sign)
{
    if ((unsigned)sign < PSIGN__COUNT) {
        nvs_put_u8("sign", (uint8_t)sign);
    }
}

bool usbd_board_blob_load(const char *key, void *out, size_t size)
{
    if (!key || !out || size == 0) {
        return false;
    }
    nvs_handle_t h;
    if (nvs_open(active_ns(), NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t got = size;
    esp_err_t err = nvs_get_blob(h, key, out, &got);
    nvs_close(h);
    return err == ESP_OK && got == size;
}

bool usbd_board_blob_save(const char *key, const void *data, size_t size)
{
    if (!key || !data || size == 0) {
        return false;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(active_ns(), NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS blob %s unavailable (%s)", key, esp_err_to_name(err));
        return false;
    }
    uint8_t stack_buf[64];
    uint8_t *prev = size <= sizeof(stack_buf) ? stack_buf : malloc(size);
    if (prev) {
        size_t bytes = size;
        bool same = nvs_get_blob(h, key, prev, &bytes) == ESP_OK && bytes == size &&
                    memcmp(prev, data, size) == 0;
        if (prev != stack_buf) {
            free(prev);
        }
        if (same) {
            nvs_close(h);
            return true;
        }
    }
    err = nvs_set_blob(h, key, data, size);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS blob %s not saved (%s)", key, esp_err_to_name(err));
    }
    return err == ESP_OK;
}

void usbd_board_device_name_prefix(const char *prefix, char *out, size_t cap)
{
    if (!out || !cap) {
        return;
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BASE);
    snprintf(out, cap, "%s-%02X%02X", (prefix && prefix[0]) ? prefix : "PORT", mac[4], mac[5]);
}

void usbd_board_device_name(char *out, size_t cap)
{
    usbd_board_device_name_prefix("PORT", out, cap);
}

static void ai_click(void *button, void *ctx)
{
    (void)button;
    (void)ctx;
    if (s.ai_cb) {
        s.ai_cb(s.key_ctx);
    }
}

static void boot_edge(void *button, void *ctx)
{
    (void)ctx;
    if (s.boot_cb) {
        s.boot_cb(iot_button_get_event(button) == BUTTON_PRESS_DOWN, s.key_ctx);
    }
}

/* The BSP's button set has the AI key only; Boot (GPIO61, left of the USB-C
 * port) is a strapping pin that is free once the app runs. */
static void boot_key_init(void)
{
    const button_config_t cfg = {0};
    const button_gpio_config_t gpio = {
        .gpio_num = BSP_BUTTON_BOOT_GPIO, .active_level = BSP_BUTTON_ACTIVE_LEVEL, .enable_power_save = true};
    button_handle_t b = NULL;
    esp_err_t err = iot_button_new_gpio_device(&cfg, &gpio, &b);
    if (err == ESP_OK) {
        err = iot_button_register_cb(b, BUTTON_PRESS_DOWN, NULL, boot_edge, NULL);
    }
    if (err == ESP_OK) {
        err = iot_button_register_cb(b, BUTTON_PRESS_UP, NULL, boot_edge, NULL);
    }
    if (err != ESP_OK) {
        if (b) {
            iot_button_delete(b);
        }
        ESP_LOGW(TAG, "Boot key unavailable (%s)", esp_err_to_name(err));
    }
}

/* Vibe Mode keeps system settings in its shared store; follow them until the
 * user picks something else inside PORT. */
static void read_vibe_defaults(usbd_lang_t *lang, bool *haptics)
{
    char v[16];
    *lang = USBD_LANG_ZH;
    *haptics = true;
    if (mosaico_shared_get("system_language", v, sizeof(v)) == ESP_OK) {
        *lang = strncmp(v, "en", 2) == 0 ? USBD_LANG_EN : USBD_LANG_ZH;
    }
    if (mosaico_shared_get("haptics", v, sizeof(v)) == ESP_OK) {
        *haptics = v[0] != '0';
    }
}

esp_err_t usbd_board_init_with_config(const usbd_board_config_t *cfg)
{
    const usbd_board_config_t def = {0};
    const usbd_board_config_t *c = cfg ? cfg : &def;
    if (c->nvs_namespace && c->nvs_namespace[0]) {
        if (strlen(c->nvs_namespace) >= sizeof(s.nvs_ns)) {
            return ESP_ERR_INVALID_ARG;
        }
        snprintf(s.nvs_ns, sizeof(s.nvs_ns), "%s", c->nvs_namespace);
    } else {
        snprintf(s.nvs_ns, sizeof(s.nvs_ns), "%s", DEFAULT_NVS_NS);
    }
    s.haptic_ms = c->haptic_ms ? c->haptic_ms : DEFAULT_HAPTIC_MS;
    uint8_t def_bright = c->default_brightness ? c->default_brightness : DEFAULT_BRIGHTNESS;
    if (def_bright > 100) {
        def_bright = 100;
    }
    s.ai_cb = c->ai_short_press;
    s.boot_cb = c->boot_key;
    s.key_ctx = c->ctx;

    usbd_lang_t vibe_lang;
    read_vibe_defaults(&vibe_lang, &s.haptics_on);
    uint8_t v;
    s.lang = nvs_get_u8_or("lang", &v, (uint8_t)vibe_lang) == ESP_OK &&
                     (v == USBD_LANG_EN || v == USBD_LANG_ZH)
                 ? (usbd_lang_t)v
                 : vibe_lang;
    nvs_get_u8_or("bright", &s.brightness, def_bright);
    if (s.brightness > 100) {
        s.brightness = 100;
    }
    bsp_display_brightness_set(s.brightness);

    s.motor_ok = bsp_motor_init() == ESP_OK;
    if (s.motor_ok) {
        const esp_timer_create_args_t args = {.callback = motor_off, .name = "haptic"};
        s.motor_ok = esp_timer_create(&args, &s.motor_off) == ESP_OK;
    }

    /* AI key: a short press is "back" (Vibe Mode rule). Holding it at power-on
     * still enters Vibe Mode; the bootloader reads it before this runs. */
    button_handle_t buttons[BSP_BUTTON_NUM] = {0};
    int count = 0;
    esp_err_t err = bsp_iot_button_create(buttons, &count, BSP_BUTTON_NUM);
    if (err == ESP_OK && count > BSP_BUTTON_AI && buttons[BSP_BUTTON_AI]) {
        iot_button_register_cb(buttons[BSP_BUTTON_AI], BUTTON_SINGLE_CLICK, NULL, ai_click, NULL);
    } else {
        ESP_LOGW(TAG, "AI key unavailable (%s)", esp_err_to_name(err));
    }
    boot_key_init();
    ESP_LOGI(TAG, "ns=%s lang=%s brightness=%u haptics=%d motor=%d", active_ns(),
             s.lang == USBD_LANG_ZH ? "zh" : "en", (unsigned)s.brightness, s.haptics_on, s.motor_ok);
    return ESP_OK;
}

esp_err_t usbd_board_init(usbd_board_key_cb_t ai_short_press, usbd_board_hold_cb_t boot_key, void *ctx)
{
    const usbd_board_config_t cfg = {
        .ai_short_press = ai_short_press,
        .boot_key = boot_key,
        .ctx = ctx,
    };
    return usbd_board_init_with_config(&cfg);
}
