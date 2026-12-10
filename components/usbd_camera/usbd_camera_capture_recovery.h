// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Invoke only after the DVP DMA stop has proved reset-safe. A recovered short
 * frame remains invalid and must never be handed to JPEG or the host. */
bool usbd_camera_capture_recover_short(unsigned controller, bool jpeg, bool established, bool complete,
                                       bool abnormal_eof, size_t received, size_t expected);
void usbd_camera_capture_recovery_reset(unsigned controller);
/* Private controller/owner handshake. The ISR keeps its entry generation and
 * publishes only after this transaction's checked DMA stop and cam_ll_stop.
 * A stream restart invalidates that token, including a late ISR publication. */
unsigned usbd_camera_capture_recovery_generation(unsigned controller);
bool usbd_camera_capture_recovery_halt(unsigned controller, unsigned generation);
bool usbd_camera_capture_recovery_halted(unsigned controller, unsigned generation);
void usbd_camera_capture_recovery_enable(bool enabled);
int usbd_camera_capture_recovery_stats(char *out, size_t capacity);
