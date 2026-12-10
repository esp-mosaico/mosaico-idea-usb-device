// SPDX-License-Identifier: Apache-2.0
// PORT controller adapter for the original Vibe Mode renderer and Wi-Fi widgets.
#pragma once

#include "usbd_ui.h"

bool ui_vibe_wifi_init(usbd_app_t *a);
void ui_vibe_wifi_destroy(usbd_app_t *a);
void ui_vibe_wifi_open(usbd_app_t *a);
void ui_vibe_wifi_leave(usbd_app_t *a);
bool ui_vibe_wifi_active(const usbd_app_t *a);
bool ui_vibe_wifi_tick(usbd_app_t *a);
bool ui_vibe_wifi_pointer(usbd_app_t *a, int x, int y, bool pressed, uint32_t now);
bool ui_vibe_wifi_back(usbd_app_t *a);
prect_t ui_vibe_wifi_render(usbd_app_t *a);
void ui_vibe_wifi_invalidate(usbd_app_t *a);
void ui_vibe_wifi_reconnect(usbd_app_t *a);
void ui_vibe_wifi_confirm_forget(usbd_app_t *a);
int ui_vibe_wifi_hit_list(const usbd_app_t *a, char *out, int cap);
