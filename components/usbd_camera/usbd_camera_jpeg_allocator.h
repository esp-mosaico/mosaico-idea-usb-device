// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stddef.h>

/* Linker wrappers for the pinned esp_new_jpeg software codec only. These ABI
 * signatures are verified against its S31 archive's allocator DWARF/symbols.
 * Hardware JPEG encoder/decoder allocation functions are not wrapped. */
void *__wrap_jpeg_calloc(size_t count, size_t size);
void *__wrap_jpeg_calloc_inner(size_t size);
void *__wrap_jpeg_calloc_align(size_t size, int alignment);
void *__wrap_jpeg_calloc_align_inner(size_t size, int alignment);
void __wrap_jpeg_free(void *pointer);
void __wrap_jpeg_free_align(void *pointer);
