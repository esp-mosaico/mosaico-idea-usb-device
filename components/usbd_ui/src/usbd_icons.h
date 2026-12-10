// SPDX-License-Identifier: Apache-2.0
// Flash-backed Essential icon masks. Neither renderer allocates memory.
#pragma once

#include "usbd_gfx.h"

void usbd_icon(pg_t *g, const char *name, int x, int y, int size, uint32_t rgb);
/* Mode order is display, audio, camera, input, network, storage. phase_ms == 0 renders
 * the settled state; a nonzero phase adds a restrained activity pulse. */
void usbd_instrument(pg_t *g, int mode, int x, int y, int size, uint32_t foreground, uint32_t accent,
                     uint32_t phase_ms);
