// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>

/* Capture owner applies only after checked controller teardown. The sensor's
 * external XCLK and all image registers are independent of this divider. */
bool usbd_camera_capture_clock_set(unsigned divider);
unsigned usbd_camera_capture_clock_divider(void);
bool usbd_camera_capture_sensor_phase_set(unsigned step);
unsigned usbd_camera_capture_sensor_phase(void);
bool usbd_camera_capture_sensor_rate_set(unsigned fps);
unsigned usbd_camera_capture_sensor_rate(void);
