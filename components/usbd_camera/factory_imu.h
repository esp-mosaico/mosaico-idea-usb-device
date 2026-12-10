// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool initialized;
    bool centered;
    uint64_t timestamp_ms;
    float sensor_pitch, sensor_roll;
    float zero_pitch, zero_roll;
} factory_imu_t;

typedef struct {
    bool initialized, moving, settling;
    int16_t accel_mg[3];
    uint32_t moving_until_ms, settling_until_ms;
} factory_camera_motion_t;

/* 0: still, 1: handheld movement, 2: rapid movement/settling. */
unsigned factory_imu_camera_motion(factory_camera_motion_t *motion, bool available,
                                   const int16_t accel_mg[3], const int16_t gyro_dps10[3], uint32_t now_ms);

/* Cached BSP samples only; no sensor I/O on the render task. */
void factory_imu_update(factory_imu_t *imu, const int16_t accel_mg[3],
                        const int16_t gyro_dps10[3], uint64_t now_ms,
                        int16_t *x, int16_t *y);
