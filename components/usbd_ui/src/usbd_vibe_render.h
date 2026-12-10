// SPDX-License-Identifier: Apache-2.0
// Read-only native hit inspection for host probes; production input stays in VUI.
#pragma once

#include "vui.h"

typedef struct {
    int x, y, w, h;
    vui_event_t event;
} usbd_vui_hit_t;

unsigned usbd_vui_hit_count(vui_handle_t ui);
bool usbd_vui_hit_get(vui_handle_t ui, unsigned index, usbd_vui_hit_t *out);
bool usbd_vui_needs_draw(vui_handle_t ui);
