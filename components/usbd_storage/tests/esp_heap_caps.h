// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1U
#define MALLOC_CAP_8BIT 2U
#define MALLOC_CAP_INTERNAL 4U
extern int usbd_test_fail_allocation;
extern int usbd_test_allocations;
static inline void *heap_caps_malloc(size_t size, unsigned capabilities)
{
    (void)capabilities;
    if (usbd_test_fail_allocation) return NULL;
    void *p = malloc(size);
    if (p) ++usbd_test_allocations;
    return p;
}
static inline void heap_caps_free(void *p)
{
    if (p) --usbd_test_allocations;
    free(p);
}
