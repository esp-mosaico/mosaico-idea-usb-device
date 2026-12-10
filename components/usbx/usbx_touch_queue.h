// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define USBX_TOUCH_QUEUE_CAP 32
/* Caller serializes producers/consumer. Only interior moves are replaceable;
 * the first position, lift and right-button transitions retain their order. */
typedef struct {
    int16_t x, y;
    bool down, right, edge;
} usbx_touch_sample_t;
typedef struct {
    usbx_touch_sample_t items[USBX_TOUCH_QUEUE_CAP];
    unsigned head, count;
    bool down[2], cancelled[2];
} usbx_touch_queue_t;

static inline void usbx_touch_queue_push(usbx_touch_queue_t *q, usbx_touch_sample_t t)
{
    unsigned kind = t.right ? 1 : 0;
    t.edge = q->down[kind] != t.down;
    q->down[kind] = t.down;
    if (q->cancelled[kind]) {
        if (!t.down) q->cancelled[kind] = false;
        return;
    }
    if (!t.edge && (t.right || !t.down)) return;
    if (!t.edge && q->count) {
        unsigned tail = (q->head + q->count - 1) % USBX_TOUCH_QUEUE_CAP;
        if (!q->items[tail].edge && !q->items[tail].right && q->items[tail].down) {
            q->items[tail] = t;
            return;
        }
    }
    if (q->count == USBX_TOUCH_QUEUE_CAP) {
        /* A stalled host can overflow even a transition-only queue. Cancel
         * both buttons and wait for lifts rather than losing an eventual up. */
        q->head = 0; q->count = 2;
        q->items[0] = (usbx_touch_sample_t){.x=t.x, .y=t.y, .edge=true};
        q->items[1] = (usbx_touch_sample_t){.right=true, .edge=true};
        q->cancelled[0] = q->down[0]; q->cancelled[1] = q->down[1];
        return;
    }
    q->items[(q->head + q->count++) % USBX_TOUCH_QUEUE_CAP] = t;
}

static inline bool usbx_touch_queue_pop(usbx_touch_queue_t *q, usbx_touch_sample_t *t)
{
    if (!q->count) return false;
    *t = q->items[q->head];
    q->head = (q->head + 1) % USBX_TOUCH_QUEUE_CAP;
    --q->count;
    return true;
}
