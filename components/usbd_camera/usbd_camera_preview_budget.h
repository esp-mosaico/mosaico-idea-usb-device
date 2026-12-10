// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Capture-task owned. Reject local work before copying any source rows;
 * missed deadlines are skipped, never replayed in a catch-up burst. */
typedef struct {
    uint32_t next_ms;
    uint32_t period_ms;
    bool armed;
} usbd_camera_preview_budget_t;

static inline bool usbd_camera_preview_period(usbd_camera_preview_budget_t *budget, uint32_t period_ms)
{
    if (period_ms < 40U || period_ms > 1000U)
        return false;
    if (budget->period_ms != period_ms) {
        budget->period_ms = period_ms;
        budget->armed = false;
    }
    return true;
}

static inline bool usbd_camera_preview_due(usbd_camera_preview_budget_t *budget, uint32_t now_ms, bool host)
{
    if (!host) {
        budget->armed = false;
        return true;
    }
    return !budget->armed || (int32_t)(now_ms - budget->next_ms) >= 0;
}

static inline void usbd_camera_preview_admitted(usbd_camera_preview_budget_t *budget, uint32_t now_ms, bool host)
{
    if (!host)
        return;
    const uint32_t period_ms = budget->period_ms ? budget->period_ms : 200U;
    if (!budget->armed || (uint32_t)(now_ms - budget->next_ms) >= period_ms)
        budget->next_ms = now_ms + period_ms;
    else
        budget->next_ms += period_ms;
    budget->armed = true;
}
