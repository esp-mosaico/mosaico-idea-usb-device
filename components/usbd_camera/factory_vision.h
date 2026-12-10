// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { FACTORY_VISION_PREVIEW, FACTORY_VISION_MOTION, FACTORY_VISION_COLOR } factory_vision_mode_t;
typedef enum { FACTORY_VISION_RED, FACTORY_VISION_GREEN, FACTORY_VISION_BLUE } factory_vision_color_t;
typedef enum { FACTORY_VISION_READY, FACTORY_VISION_LEARNING, FACTORY_VISION_SCENE_CHANGED, FACTORY_VISION_UNAVAILABLE } factory_vision_status_t;
#define FACTORY_VISION_BOXES 4U
typedef struct { uint16_t x, y, w, h; } factory_vision_box_t;
typedef struct {
    factory_vision_status_t status;
    uint8_t count;
    factory_vision_box_t boxes[FACTORY_VISION_BOXES];
} factory_vision_result_t;
typedef struct factory_vision factory_vision_t;

/* Caller owns one workspace; process performs no allocation. RGB565 is the
 * already rotated/cropped preview, so boxes have the same coordinate system. */
size_t factory_vision_workspace_size(void);
factory_vision_t *factory_vision_init(void *workspace, size_t bytes);
void factory_vision_reset(factory_vision_t *vision);
/* Physical IMU evidence: 0 still, 1 handheld movement, 2 rapid/settling. */
void factory_vision_set_camera_motion(factory_vision_t *vision, unsigned level);
bool factory_vision_process(factory_vision_t *vision, const uint16_t *pixels, size_t count,
                            unsigned width, unsigned height, factory_vision_mode_t mode,
                            factory_vision_color_t color, uint32_t now_ms,
                            factory_vision_result_t *result);
void factory_vision_draw(uint16_t *pixels, size_t count, unsigned width, unsigned height,
                        const factory_vision_result_t *result, factory_vision_mode_t mode,
                        factory_vision_color_t color);
