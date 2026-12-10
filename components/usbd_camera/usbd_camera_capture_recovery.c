// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_capture_recovery.h"
#include <limits.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define IRAM_ATTR
#endif

#define CONTROLLERS 2U
#define SHORT_TOLERANCE 1024U
/* Clean EOF can leave a sub-1KiB DMA tail under simultaneous USB/preview load.
 * Discard at most four such images (160ms at25fps) before treating the stream
 * as persistently faulty. No partial image is accepted. */
#define SHORT_RUN_LIMIT 4U
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "DVP recovery counters must be lock-free in ISR");
_Static_assert(UINT_MAX == UINT32_MAX, "DVP recovery state requires a 32-bit unsigned int");
#define CAPTURE_HALTED (1U << 31)
#define CAPTURE_EXHAUSTED (1U << 30)
#define CAPTURE_GENERATION_MASK (CAPTURE_EXHAUSTED - 1U)
static atomic_uint enabled = ATOMIC_VAR_INIT(1U);
static atomic_uint streak[CONTROLLERS], shorts, resumed, halted, last_missing, halted_missing, halted_run;
static atomic_uint capture_state[CONTROLLERS];

void usbd_camera_capture_recovery_enable(bool on)
{
    atomic_store(&enabled, on ? 1U : 0U);
}

void usbd_camera_capture_recovery_reset(unsigned controller)
{
    if (controller >= CONTROLLERS)
        return;
    atomic_store(&streak[controller], 0U);
    /* The controller serializes starts with its spinlock. An old ISR may
     * still publish its old token, so it must compare rather than retag it.
     * Never recycle a token: exhaustion disables the fast path until reboot. */
    const unsigned previous = atomic_load_explicit(&capture_state[controller], memory_order_acquire);
    const unsigned generation = previous & CAPTURE_GENERATION_MASK;
    const unsigned next = (previous & CAPTURE_EXHAUSTED) || generation == CAPTURE_GENERATION_MASK
                              ? CAPTURE_EXHAUSTED : generation + 1U;
    atomic_store_explicit(&capture_state[controller], next, memory_order_release);
}

unsigned IRAM_ATTR usbd_camera_capture_recovery_generation(unsigned controller)
{
    if (controller >= CONTROLLERS)
        return 0U;
    const unsigned state = atomic_load_explicit(&capture_state[controller], memory_order_acquire);
    return state & CAPTURE_EXHAUSTED ? 0U : state & CAPTURE_GENERATION_MASK;
}

bool IRAM_ATTR usbd_camera_capture_recovery_halt(unsigned controller, unsigned generation)
{
    if (controller >= CONTROLLERS || !generation || generation > CAPTURE_GENERATION_MASK)
        return false;
    /* Stop success proves this DMA transaction quiescent (parked or reset
     * safely); the caller also stopped CAM. Historical diagnostic counters
     * and unsampled stop registers are deliberately not part of this proof. */
    unsigned expected = generation;
    return atomic_compare_exchange_strong_explicit(&capture_state[controller], &expected,
                                                   generation | CAPTURE_HALTED,
                                                   memory_order_release, memory_order_relaxed);
}

bool usbd_camera_capture_recovery_halted(unsigned controller, unsigned generation)
{
    return controller < CONTROLLERS && generation && generation <= CAPTURE_GENERATION_MASK &&
           atomic_load_explicit(&capture_state[controller], memory_order_acquire) == (generation | CAPTURE_HALTED);
}

bool IRAM_ATTR usbd_camera_capture_recover_short(unsigned controller, bool jpeg, bool established, bool complete,
                                                bool abnormal_eof, size_t received, size_t expected)
{
    if (controller >= CONTROLLERS || jpeg)
        return false;
    if (complete || !established) {
        atomic_store(&streak[controller], 0U);
        return false;
    }
    unsigned run = atomic_fetch_add(&streak[controller], 1U) + 1U;
    size_t missing = received < expected ? expected - received : 0U;
    atomic_fetch_add(&shorts, 1U);
    atomic_store(&last_missing, missing > UINT32_MAX ? UINT32_MAX : (unsigned)missing);
    bool recover = atomic_load(&enabled) && !abnormal_eof && expected > SHORT_TOLERANCE &&
                   missing && missing <= SHORT_TOLERANCE && run <= SHORT_RUN_LIMIT;
    if (!recover) {
        atomic_store(&halted_missing, missing > UINT32_MAX ? UINT32_MAX : (unsigned)missing);
        atomic_store(&halted_run, run);
    }
    atomic_fetch_add(recover ? &resumed : &halted, 1U);
    return recover;
}

int usbd_camera_capture_recovery_stats(char *out, size_t capacity)
{
    return snprintf(out, capacity,
                    "{\"enabled\":%u,\"shorts\":%u,\"resumed\":%u,\"halted\":%u,\"last_missing\":%u,"
                    "\"halted_missing\":%u,\"halted_run\":%u,\"capture_state\":[%u,%u]}",
                    atomic_load(&enabled), atomic_load(&shorts), atomic_load(&resumed), atomic_load(&halted),
                    atomic_load(&last_missing), atomic_load(&halted_missing), atomic_load(&halted_run),
                    atomic_load(&capture_state[0]), atomic_load(&capture_state[1]));
}
