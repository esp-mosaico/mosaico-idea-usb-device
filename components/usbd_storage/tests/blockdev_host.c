// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_blockdev.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PAGE 512U
#define PAGES 24U
#define BYTES (PAGE * PAGES)

int usbd_test_fail_allocation;
int usbd_test_allocations;

typedef struct {
    esp_blockdev_t dev;
    uint8_t data[BYTES], durable[BYTES];
    unsigned reads, writes, trims, erases, syncs, releases, gc;
    unsigned fail_write_call;
    bool partial_write, fail_read, fail_trim, fail_sync, fail_release, released;
} backing_t;

static backing_t *owner(esp_blockdev_handle_t dev)
{
    backing_t *b = dev->ctx;
    assert(!b->released);
    return b;
}

static esp_err_t source_read(esp_blockdev_handle_t dev, uint8_t *out, size_t capacity,
                              uint64_t address, size_t size)
{
    backing_t *b = owner(dev);
    assert(capacity >= size && address <= BYTES && size <= BYTES - address);
    ++b->reads;
    if (b->fail_read) {
        memset(out, 0x13, size);
        return ESP_FAIL;
    }
    memcpy(out, b->data + address, size);
    return ESP_OK;
}

static esp_err_t source_write(esp_blockdev_handle_t dev, const uint8_t *in,
                               uint64_t address, size_t size)
{
    backing_t *b = owner(dev);
    assert(address <= BYTES && size <= BYTES - address);
    ++b->writes;
    if (b->writes == b->fail_write_call) {
        if (b->partial_write) memcpy(b->data + address, in, size / 2U);
        return ESP_FAIL;
    }
    memcpy(b->data + address, in, size);
    return ESP_OK;
}

static esp_err_t source_ioctl(esp_blockdev_handle_t dev, const uint8_t command, void *args)
{
    backing_t *b = owner(dev);
    if (command != ESP_BLOCKDEV_CMD_MARK_DELETED && command != ESP_BLOCKDEV_CMD_ERASE_CONTENTS) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const esp_blockdev_cmd_arg_erase_t *range = args;
    assert(range && range->start_addr <= BYTES && range->erase_len <= BYTES - range->start_addr);
    ++b->trims;
    if (b->fail_trim) return ESP_FAIL;
    memset(b->data + range->start_addr, 0xff, range->erase_len);
    return ESP_OK;
}

static esp_err_t source_erase(esp_blockdev_handle_t dev, uint64_t address, size_t size)
{
    backing_t *b = owner(dev);
    ++b->erases;
    esp_blockdev_cmd_arg_erase_t range = {.start_addr = address, .erase_len = size};
    esp_err_t err = source_ioctl(dev, ESP_BLOCKDEV_CMD_MARK_DELETED, &range);
    if (err == ESP_OK) ++b->gc; /* Pinned NAND WL erase also invokes explicit GC. */
    return err;
}

static esp_err_t source_sync(esp_blockdev_handle_t dev)
{
    backing_t *b = owner(dev);
    ++b->syncs;
    if (b->fail_sync) return ESP_FAIL;
    memcpy(b->durable, b->data, sizeof(b->durable));
    return ESP_OK;
}

static esp_err_t source_release(esp_blockdev_handle_t dev)
{
    backing_t *b = owner(dev);
    ++b->releases;
    b->released = true;
    return b->fail_release ? ESP_FAIL : ESP_OK;
}

static const esp_blockdev_ops_t SOURCE_OPS = {
    .read = source_read, .write = source_write, .erase = source_erase,
    .ioctl = source_ioctl, .sync = source_sync, .release = source_release,
};

static void initialize(backing_t *b)
{
    memset(b, 0, sizeof(*b));
    for (size_t i = 0; i < sizeof(b->data); ++i) b->data[i] = (uint8_t)(i * 17U + i / PAGE);
    memcpy(b->durable, b->data, sizeof(b->durable));
    b->dev.ctx = b;
    b->dev.device_flags.default_val_after_erase = true;
    b->dev.geometry = (esp_blockdev_geometry_t){
        .disk_size = BYTES, .read_size = PAGE, .write_size = PAGE, .erase_size = PAGE,
        .recommended_read_size = PAGE, .recommended_write_size = PAGE,
        .recommended_erase_size = PAGE,
    };
    b->dev.ops = &SOURCE_OPS;
}

static void read_page(esp_blockdev_handle_t dev, unsigned page, const uint8_t *expected)
{
    uint8_t out[PAGE];
    assert(dev->ops->read(dev, out, sizeof(out), page * PAGE, sizeof(out)) == ESP_OK);
    assert(!memcmp(out, expected, sizeof(out)));
}

static void coalescing_and_remount(void)
{
    backing_t baseline, improved;
    initialize(&baseline);
    initialize(&improved);
    esp_blockdev_handle_t dev = NULL;
    assert(usbd_storage_blockdev_wrap(&improved.dev, 64U * 1024U, &dev) == ESP_OK);
    assert(!memcmp(&dev->geometry, &improved.dev.geometry, sizeof(dev->geometry)));
    uint8_t page[PAGE], erased[PAGE];
    memset(erased, 0xff, sizeof(erased));
    for (unsigned i = 0; i < 8; ++i) {
        memset(page, (int)(0x30U + i), sizeof(page));
        assert(baseline.dev.ops->erase(&baseline.dev, i * PAGE, PAGE) == ESP_OK);
        assert(baseline.dev.ops->write(&baseline.dev, page, i * PAGE, PAGE) == ESP_OK);
        assert(dev->ops->erase(dev, i * PAGE, PAGE) == ESP_OK);
        read_page(dev, i, erased);
        assert(dev->ops->write(dev, page, i * PAGE, PAGE) == ESP_OK);
        read_page(dev, i, page);
    }
    assert(dev->ops->sync(dev) == ESP_OK && source_sync(&baseline.dev) == ESP_OK);
    assert(!memcmp(baseline.durable, improved.durable, BYTES));
    assert(improved.trims == 0 && improved.erases == 0 && improved.gc == 0);
    assert(baseline.trims == 8 && baseline.gc == 8 && improved.writes == baseline.writes);
    assert(dev->ops->release(dev) == ESP_OK && improved.releases == 1);

    /* A fresh facade sees persisted data and unrelated pages unchanged. */
    improved.released = false;
    memcpy(improved.data, improved.durable, BYTES);
    assert(usbd_storage_blockdev_wrap(&improved.dev, 64U * 1024U, &dev) == ESP_OK);
    for (unsigned i = 0; i < PAGES; ++i) read_page(dev, i, baseline.durable + i * PAGE);
    assert(dev->ops->release(dev) == ESP_OK && usbd_test_allocations == 0);
    printf("erase/program pairs: trim %u -> %u, explicit GC %u -> %u; persisted bytes identical\n",
           baseline.trims, improved.trims, baseline.gc, improved.gc);
}

static void cache_and_bounds(void)
{
    backing_t b;
    initialize(&b);
    esp_blockdev_handle_t dev = NULL;
    assert(usbd_storage_blockdev_wrap(&b.dev, 2U * PAGE, &dev) == ESP_OK);
    for (unsigned i = 0; i < 8; ++i) read_page(dev, 3, b.data + 3U * PAGE);
    assert(b.reads == 1);
    read_page(dev, 4, b.data + 4U * PAGE);
    read_page(dev, 3, b.data + 3U * PAGE);
    read_page(dev, 5, b.data + 5U * PAGE);
    read_page(dev, 4, b.data + 4U * PAGE);
    assert(b.reads == 4); /* Page 4 was the least recently used victim. */
    uint8_t page[PAGE];
    memset(page, 0x64, sizeof(page));
    assert(dev->ops->write(dev, page, 4U * PAGE, PAGE) == ESP_OK);
    read_page(dev, 4, page);
    assert(b.reads == 5);
    assert(dev->ops->sync(dev) == ESP_OK);
    read_page(dev, 4, page);
    assert(b.reads == 5); /* A successful barrier preserves clean read entries. */
    unsigned calls = b.reads + b.writes + b.trims + b.syncs;
    assert(dev->ops->read(dev, NULL, 0, BYTES, 0) == ESP_OK);
    assert(dev->ops->write(dev, NULL, BYTES, 0) == ESP_OK);
    assert(dev->ops->erase(dev, BYTES, 0) == ESP_OK);
    assert(dev->ops->read(dev, page, sizeof(page), BYTES, PAGE) == ESP_ERR_INVALID_SIZE);
    assert(dev->ops->write(dev, page, UINT64_MAX, PAGE) == ESP_ERR_INVALID_SIZE);
    assert(dev->ops->erase(dev, 1, PAGE) == ESP_ERR_INVALID_SIZE);
    assert(dev->ops->read(dev, page, PAGE - 1, 0, PAGE) == ESP_ERR_INVALID_ARG);
    assert(dev->ops->read(dev, NULL, PAGE, 0, PAGE) == ESP_ERR_INVALID_ARG);
    esp_blockdev_cmd_arg_erase_t bad = {.start_addr = UINT64_MAX, .erase_len = PAGE};
    assert(dev->ops->ioctl(dev, ESP_BLOCKDEV_CMD_MARK_DELETED, &bad) == ESP_ERR_INVALID_SIZE);
    assert(calls == b.reads + b.writes + b.trims + b.syncs);
    assert(dev->ops->release(dev) == ESP_OK && usbd_test_allocations == 0);
    puts("logical read cache: 8 repeated reads -> 1 source read; bounds and EOF passed");
}

static void pending_and_failures(void)
{
    backing_t b;
    initialize(&b);
    esp_blockdev_handle_t dev = NULL;
    assert(usbd_storage_blockdev_wrap(&b.dev, 2U * PAGE, &dev) == ESP_OK);
    uint8_t page[PAGE], erased[PAGE], two_pages[2U * PAGE];
    memset(page, 0x72, sizeof(page));
    memset(erased, 0xff, sizeof(erased));
    memset(two_pages, 0x91, sizeof(two_pages));
    read_page(dev, 2, b.data + 2U * PAGE);
    assert(dev->ops->erase(dev, 2U * PAGE, PAGE) == ESP_OK);
    assert(dev->ops->erase(dev, 2U * PAGE, PAGE) == ESP_OK && b.trims == 0);
    read_page(dev, 2, erased);
    b.fail_write_call = b.writes + 1;
    b.partial_write = true;
    assert(dev->ops->write(dev, page, 2U * PAGE, PAGE) == ESP_FAIL);
    read_page(dev, 2, erased); /* Failed program must not expose partial cached data. */
    b.fail_write_call = 0;
    assert(dev->ops->write(dev, page, 2U * PAGE, PAGE) == ESP_OK && b.trims == 0);
    read_page(dev, 2, page);

    assert(dev->ops->erase(dev, 3U * PAGE, PAGE) == ESP_OK);
    b.fail_trim = true;
    unsigned writes = b.writes;
    assert(dev->ops->write(dev, page, 4U * PAGE, PAGE) == ESP_FAIL && b.writes == writes);
    assert(dev->ops->sync(dev) == ESP_FAIL);
    read_page(dev, 3, erased);
    b.fail_trim = false;
    assert(dev->ops->sync(dev) == ESP_OK);
    read_page(dev, 3, erased);
    assert(!memcmp(b.durable + 3U * PAGE, erased, PAGE));

    assert(dev->ops->erase(dev, 5U * PAGE, 2U * PAGE) == ESP_OK);
    read_page(dev, 5, erased);
    read_page(dev, 6, erased);
    assert(dev->ops->write(dev, two_pages, 6U * PAGE, sizeof(two_pages)) == ESP_OK);
    assert(dev->ops->sync(dev) == ESP_OK);
    assert(!memcmp(b.durable + 6U * PAGE, two_pages, sizeof(two_pages)));

    /* Failed/partial unmatched writes invalidate cached pages before forwarding. */
    read_page(dev, 8, b.data + 8U * PAGE);
    b.fail_write_call = b.writes + 1;
    assert(dev->ops->write(dev, page, 8U * PAGE, PAGE) == ESP_FAIL);
    read_page(dev, 8, b.data + 8U * PAGE);
    b.fail_write_call = 0;
    b.fail_read = true;
    assert(dev->ops->read(dev, page, PAGE, 10U * PAGE, PAGE) == ESP_FAIL);
    b.fail_read = false;
    read_page(dev, 10, b.data + 10U * PAGE);

    assert(dev->ops->erase(dev, 11U * PAGE, PAGE) == ESP_OK);
    b.fail_sync = true;
    assert(dev->ops->sync(dev) == ESP_FAIL);
    b.fail_sync = false;
    assert(dev->ops->sync(dev) == ESP_OK);
    assert(!memcmp(b.durable + 11U * PAGE, erased, PAGE));
    esp_blockdev_cmd_arg_erase_t trim = {.start_addr = 2U * PAGE, .erase_len = PAGE};
    assert(dev->ops->ioctl(dev, ESP_BLOCKDEV_CMD_MARK_DELETED, &trim) == ESP_OK);
    read_page(dev, 2, erased);
    assert(dev->ops->erase(dev, 12U * PAGE, PAGE) == ESP_OK);
    assert(dev->ops->release(dev) == ESP_OK);
    assert(!memcmp(b.durable + 12U * PAGE, erased, PAGE));
    assert(usbd_test_allocations == 0);

    initialize(&b);
    assert(usbd_storage_blockdev_wrap(&b.dev, 0, &dev) == ESP_OK);
    bool released_flag = false;
    usbd_storage_blockdev_set_release_flag(dev, &released_flag);
    assert(!released_flag);
    assert(dev->ops->erase(dev, 1U * PAGE, PAGE) == ESP_OK);
    b.fail_trim = true;
    b.fail_release = true;
    assert(dev->ops->release(dev) == ESP_FAIL && released_flag && b.releases == 1 && usbd_test_allocations == 0);
    initialize(&b);
    usbd_test_fail_allocation = 1;
    assert(usbd_storage_blockdev_wrap(&b.dev, 0, &dev) == ESP_ERR_NO_MEM && !dev && !b.released);
    usbd_test_fail_allocation = 0;
    assert(usbd_storage_blockdev_wrap(&b.dev, 65537, &dev) == ESP_ERR_INVALID_ARG && !dev);
}

int main(void)
{
    coalescing_and_remount();
    cache_and_bounds();
    pending_and_failures();
    puts("PORT NAND facade: persistence, ordering, failure and ownership gates passed");
    return 0;
}
