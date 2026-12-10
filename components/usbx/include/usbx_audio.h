// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Board-side mute for AUDIO and DISPLAY (mic=false selects the speaker).
 * The host retains its independent volume/mute controls. Task context only.
 */
void usbx_set_local_mute(bool mic, bool muted);

#ifdef __cplusplus
}
#endif
