// SPDX-License-Identifier: Apache-2.0
#include "usbd_camera_jpeg_allocator.h"

#include <stdint.h>
#include "esp_heap_caps.h"

/* Software JPEG has no DMA access to its private context/Huffman/scaler work
 * buffers. Preserve internal DMA RAM for the display and native I2C instead
 * of the codec's original INTERNAL-first fallback policy. */
#define SOFTWARE_JPEG_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

void *__wrap_jpeg_calloc(size_t count, size_t size)
{
    if (!count || !size || count > SIZE_MAX / size) return NULL;
    return heap_caps_calloc(count, size, SOFTWARE_JPEG_CAPS);
}

void *__wrap_jpeg_calloc_inner(size_t size)
{
    return __wrap_jpeg_calloc(1, size);
}

void *__wrap_jpeg_calloc_align(size_t size, int requested_alignment)
{
    if (!size || requested_alignment <= 0) return NULL;
    size_t alignment = (size_t)requested_alignment;
    if (alignment & (alignment - 1U)) return NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    if (size > SIZE_MAX - (alignment - 1U)) return NULL;
    return heap_caps_aligned_calloc(alignment, 1, size, SOFTWARE_JPEG_CAPS);
}

void *__wrap_jpeg_calloc_align_inner(size_t size, int alignment)
{
    return __wrap_jpeg_calloc_align(size, alignment);
}

void __wrap_jpeg_free(void *pointer)
{
    heap_caps_free(pointer);
}

void __wrap_jpeg_free_align(void *pointer)
{
    /* The pinned helper also frees the returned aligned pointer directly;
     * there is no hidden prefix or separate base pointer to reconstruct. */
    heap_caps_free(pointer);
}
