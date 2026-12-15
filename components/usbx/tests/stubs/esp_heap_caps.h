// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_CACHE_ALIGNED 2
static inline void *heap_caps_malloc(size_t n, unsigned caps) {(void)caps;return malloc(n);}
static inline void heap_caps_free(void *p) {free(p);}
