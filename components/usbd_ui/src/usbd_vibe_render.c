// SPDX-License-Identifier: Apache-2.0
// Share Vibe's renderer with a build-local row-capacity adaptation. Drawing,
// hit-testing, scrolling, keyboard behavior and resource bytes remain shared.
#include "usbd_ui.h"
#include "usbd_vui_core.inc"
#include "usbd_vibe_render.h"

_Static_assert(USBD_APS <= ROWS, "Vibe lists must accept every PORT scan result");

unsigned usbd_vui_hit_count(vui_handle_t ui)
{
    return ui ? ui->hit_count : 0;
}

bool usbd_vui_needs_draw(vui_handle_t ui)
{
    return ui && ui->dirty;
}

bool usbd_vui_hit_get(vui_handle_t ui, unsigned index, usbd_vui_hit_t *out)
{
    if (!ui || !out || index >= ui->hit_count) {
        return false;
    }
    const hit_t *h = &ui->hits[index];
    *out = (usbd_vui_hit_t){.x = h->rect.x, .y = h->rect.y, .w = h->rect.w, .h = h->rect.h, .event = h->event};
    return true;
}
