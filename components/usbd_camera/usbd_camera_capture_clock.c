// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_capture_clock.h"
#include <stdatomic.h>

static atomic_uint core_divider = ATOMIC_VAR_INIT(1U);
static atomic_uint sensor_phase;
static atomic_uint sensor_rate = ATOMIC_VAR_INIT(25U);

bool usbd_camera_capture_clock_set(unsigned divider)
{
    if (divider != 1U && divider != 2U)
        return false;
    atomic_store(&core_divider, divider);
    return true;
}

unsigned usbd_camera_capture_clock_divider(void)
{
    return atomic_load(&core_divider);
}

bool usbd_camera_capture_sensor_phase_set(unsigned step)
{
    if (step > 3U)
        return false;
    atomic_store(&sensor_phase, step);
    return true;
}

unsigned usbd_camera_capture_sensor_phase(void)
{
    return atomic_load(&sensor_phase);
}

bool usbd_camera_capture_sensor_rate_set(unsigned fps)
{
    if (fps != 15U && fps != 25U)
        return false;
    atomic_store(&sensor_rate, fps);
    return true;
}

unsigned usbd_camera_capture_sensor_rate(void)
{
    return atomic_load(&sensor_rate);
}
