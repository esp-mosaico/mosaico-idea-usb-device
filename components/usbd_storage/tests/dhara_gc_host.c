// SPDX-License-Identifier: Apache-2.0
// Execute the actual pinned map/journal on strict, page-program-once RAM NAND.
#include "dhara/map.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PAGE 512U
#define PPB 16U
#define BLOCKS 64U
#define PAGES (PPB * BLOCKS)

static uint8_t media[PAGES][PAGE];
static bool programmed[PAGES];
static uint32_t tags[PAGES];
static unsigned long long gc_calls, reads, programs, copies;
static unsigned max_write_gc;

void __attribute__((no_instrument_function)) __cyg_profile_func_enter(void *function, void *caller)
{
    (void)caller;
    if (function == (void *)dhara_map_gc) ++gc_calls;
}

void __attribute__((no_instrument_function)) __cyg_profile_func_exit(void *function, void *caller)
{
    (void)function; (void)caller;
}

int dhara_nand_is_bad(const struct dhara_nand *n, dhara_block_t block)
{
    (void)n; assert(block < BLOCKS); return 0;
}

void dhara_nand_mark_bad(const struct dhara_nand *n, dhara_block_t block)
{
    (void)n; (void)block; assert(!"Unexpected NAND recovery in a fault-free gate");
}

int dhara_nand_erase(const struct dhara_nand *n, dhara_block_t block, dhara_error_t *err)
{
    (void)n; (void)err; assert(block < BLOCKS);
    for (unsigned p = block * PPB; p < (block + 1U) * PPB; ++p) {
        memset(media[p], 0xff, PAGE);
        programmed[p] = false;
    }
    return 0;
}

int dhara_nand_prog(const struct dhara_nand *n, dhara_page_t page,
                     const uint8_t *data, dhara_error_t *err)
{
    (void)n; (void)err; assert(page < PAGES && !programmed[page]);
    memcpy(media[page], data, PAGE);
    programmed[page] = true;
    ++programs;
    return 0;
}

int dhara_nand_is_free(const struct dhara_nand *n, dhara_page_t page)
{
    (void)n; assert(page < PAGES); return !programmed[page];
}

int dhara_nand_read(const struct dhara_nand *n, dhara_page_t page, size_t offset,
                     size_t length, uint8_t *data, dhara_error_t *err)
{
    (void)n; (void)err; assert(page < PAGES && offset <= PAGE && length <= PAGE - offset);
    memcpy(data, media[page] + offset, length);
    ++reads;
    return 0;
}

int dhara_nand_copy(const struct dhara_nand *n, dhara_page_t from, dhara_page_t to, dhara_error_t *err)
{
    (void)n; (void)err; assert(from < PAGES && to < PAGES && !programmed[to]);
    memcpy(media[to], media[from], PAGE);
    programmed[to] = true;
    ++copies;
    return 0;
}

static void pattern(uint8_t *data, uint32_t slot, uint32_t tag)
{
    for (unsigned i = 0; i < PAGE; ++i) data[i] = (uint8_t)(slot * 29U + tag * 17U + i);
}

static uint32_t key(uint32_t slot, uint32_t capacity)
{
    return slot == capacity - 1U ? 0x10000000U : slot;
}

static void write_slot(struct dhara_map *map, uint32_t slot, uint32_t tag, uint32_t capacity)
{
    uint8_t data[PAGE];
    pattern(data, slot, tag);
    dhara_error_t err = DHARA_E_NONE;
    unsigned long long before = gc_calls;
    assert(dhara_map_write(map, key(slot, capacity), data, &err) == 0);
    unsigned count = (unsigned)(gc_calls - before);
    assert(count <= 46); /* The original per-write bound must remain intact. */
    if (count > max_write_gc) max_write_gc = count;
    tags[slot] = tag;
}

static void verify(struct dhara_map *map, unsigned count, unsigned capacity)
{
    uint8_t expected[PAGE], actual[PAGE];
    for (unsigned slot = 0; slot < count; ++slot) {
        pattern(expected, slot, tags[slot]);
        dhara_error_t err = DHARA_E_NONE;
        assert(dhara_map_read(map, key(slot, capacity), actual, &err) == 0);
        assert(!memcmp(actual, expected, PAGE));
    }
}

int main(void)
{
    memset(media, 0xff, sizeof(media));
    const struct dhara_nand nand = {.log2_page_size = 9, .log2_ppb = 4, .num_blocks = BLOCKS};
    uint8_t buffer[PAGE];
    struct dhara_map map;
    dhara_map_init(&map, &nand, buffer, 45);
    unsigned capacity = dhara_map_capacity(&map);
    assert(capacity > 128 && capacity < PAGES);
    unsigned low_live = capacity / 4U;
    dhara_error_t err = DHARA_E_NONE;
    for (unsigned i = 0; i < low_live; ++i) write_slot(&map, i, 1, capacity);
    for (unsigned i = 0; i < 1500; ++i) {
        write_slot(&map, (i * 17U) % low_live, i + 2U, capacity);
        if (i % 8U == 7U) assert(dhara_map_sync(&map, &err) == 0);
    }
    assert(dhara_map_sync(&map, &err) == 0);
    verify(&map, low_live, capacity);
    dhara_map_init(&map, &nand, buffer, 45);
    assert(dhara_map_resume(&map, &err) == 0 && dhara_map_capacity(&map) >= capacity);
    verify(&map, low_live, capacity);
    for (unsigned i = low_live; i < capacity; ++i) write_slot(&map, i, i + 9U, capacity);
    assert(dhara_map_size(&map) == capacity);
    for (unsigned i = 0; i < 128; ++i) write_slot(&map, (i * 19U) % capacity, i + 100U, capacity);
    uint8_t extra[PAGE] = {0};
    /* Count, rather than the sparse key's magnitude, enforces advertised size. */
    while (dhara_map_size(&map) < dhara_map_capacity(&map)) {
        unsigned slot = dhara_map_size(&map);
        assert(slot < PAGES);
        write_slot(&map, slot, 7, capacity);
    }
    assert(dhara_map_write(&map, 0x20000000U, extra, &err) < 0 && err == DHARA_E_MAP_FULL);
    assert(dhara_map_sync(&map, &err) == 0);
    dhara_map_init(&map, &nand, buffer, 45);
    assert(dhara_map_resume(&map, &err) == 0);
    verify(&map, capacity, capacity);
    printf("{\"capacity\":%u,\"gc\":%llu,\"reads\":%llu,\"programs\":%llu,\"copies\":%llu,\"max_write_gc\":%u}\n",
           capacity, gc_calls, reads, programs, copies, max_write_gc);
    return 0;
}
