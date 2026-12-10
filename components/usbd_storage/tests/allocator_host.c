// SPDX-License-Identifier: Apache-2.0
// Actual pinned LittleFS allocator traversal through the production facade.
#include "usbd_storage_blockdev.h"
#include "usbd_storage_allocator.h"
#include "lfs.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 2048U
#define DISK_BYTES (4U * 1024U * 1024U)
#define FILE_BYTES (64U * 1024U)
#define FILE_COUNT 32U

int usbd_test_fail_allocation, usbd_test_allocations;
static unsigned allocations, fail_allocation;
static void *ctz_symbol;
static unsigned ctz_traversals;
void *usbd_allocator_test_ctz_symbol(void);

void __attribute__((no_instrument_function)) __cyg_profile_func_enter(void *function, void *caller)
{
    (void)caller;
    if (function == ctz_symbol) ++ctz_traversals;
}

void __attribute__((no_instrument_function)) __cyg_profile_func_exit(void *function, void *caller)
{
    (void)function;
    (void)caller;
}

void *allocator_test_malloc(size_t size)
{
    if (++allocations == fail_allocation) return NULL;
    return malloc(size);
}

void allocator_test_free(void *p)
{
    free(p);
}

typedef struct {
    esp_blockdev_t dev;
    uint8_t *data, *durable;
    uint64_t full_bytes, short_bytes;
    unsigned full_reads, short_reads;
    bool fallback, fail_slice, released;
} ramdisk_t;

typedef struct {
    uint64_t bytes;
    unsigned full_reads, short_reads;
    unsigned ctz_traversals;
} measurement_t;

static ramdisk_t *ram(esp_blockdev_handle_t dev)
{
    ramdisk_t *disk = dev->ctx;
    assert(!disk->released);
    return disk;
}

static esp_err_t read_full(esp_blockdev_handle_t dev, uint8_t *out, size_t capacity,
                            uint64_t address, size_t length)
{
    ramdisk_t *disk = ram(dev);
    assert(out && capacity >= length && address % PAGE == 0 && length % PAGE == 0);
    assert(address <= DISK_BYTES && length <= DISK_BYTES - address);
    ++disk->full_reads;
    disk->full_bytes += length;
    memcpy(out, disk->data + address, length);
    return ESP_OK;
}

static esp_err_t read_slice(esp_blockdev_handle_t dev, uint8_t *out, uint64_t address,
                             size_t length, bool *full_page_required)
{
    ramdisk_t *disk = ram(dev);
    assert(out && full_page_required && address <= DISK_BYTES && length <= DISK_BYTES - address);
    assert(address % PAGE + length <= PAGE);
    ++disk->short_reads;
    disk->short_bytes += length;
    *full_page_required = disk->fallback;
    disk->fallback = false;
    if (disk->fail_slice) return ESP_FAIL;
    memset(out, 0x31, length); /* A fallback must replace this untrusted slice. */
    if (!*full_page_required) memcpy(out, disk->data + address, length);
    return ESP_OK;
}

static esp_err_t write_full(esp_blockdev_handle_t dev, const uint8_t *in, uint64_t address, size_t length)
{
    ramdisk_t *disk = ram(dev);
    assert(in && address % PAGE == 0 && length % PAGE == 0);
    assert(address <= DISK_BYTES && length <= DISK_BYTES - address);
    memcpy(disk->data + address, in, length);
    return ESP_OK;
}

static esp_err_t erase_full(esp_blockdev_handle_t dev, uint64_t address, size_t length)
{
    ramdisk_t *disk = ram(dev);
    assert(address % PAGE == 0 && length % PAGE == 0);
    assert(address <= DISK_BYTES && length <= DISK_BYTES - address);
    memset(disk->data + address, 0xff, length);
    return ESP_OK;
}

static esp_err_t sync_disk(esp_blockdev_handle_t dev)
{
    ramdisk_t *disk = ram(dev);
    memcpy(disk->durable, disk->data, DISK_BYTES);
    return ESP_OK;
}

static esp_err_t ioctl_disk(esp_blockdev_handle_t dev, uint8_t command, void *args)
{
    if (command != ESP_BLOCKDEV_CMD_MARK_DELETED) return ESP_ERR_NOT_SUPPORTED;
    esp_blockdev_cmd_arg_erase_t *range = args;
    return erase_full(dev, range->start_addr, range->erase_len);
}

static esp_err_t release_disk(esp_blockdev_handle_t dev)
{
    ram(dev)->released = true;
    return ESP_OK;
}

static const esp_blockdev_ops_t DISK_OPS = {
    .read = read_full, .write = write_full, .erase = erase_full,
    .sync = sync_disk, .ioctl = ioctl_disk, .release = release_disk,
};

static void initialize(ramdisk_t *disk, const uint8_t *seed)
{
    memset(disk, 0, sizeof(*disk));
    disk->data = malloc(DISK_BYTES);
    disk->durable = malloc(DISK_BYTES);
    assert(disk->data && disk->durable);
    if (seed) memcpy(disk->data, seed, DISK_BYTES);
    else memset(disk->data, 0xff, DISK_BYTES);
    memcpy(disk->durable, disk->data, DISK_BYTES);
    disk->dev = (esp_blockdev_t){
        .ctx = disk,
        .device_flags = {.default_val_after_erase = true},
        .geometry = {.disk_size = DISK_BYTES, .read_size = PAGE, .write_size = PAGE, .erase_size = PAGE,
                     .recommended_read_size = PAGE, .recommended_write_size = PAGE,
                     .recommended_erase_size = PAGE},
        .ops = &DISK_OPS,
    };
}

static int fs_read(const struct lfs_config *cfg, lfs_block_t block, lfs_off_t off,
                     void *out, lfs_size_t length)
{
    esp_blockdev_handle_t dev = cfg->context;
    return dev->ops->read(dev, out, length, (uint64_t)block * PAGE + off, length) == ESP_OK ? 0 : LFS_ERR_IO;
}

static int fs_prog(const struct lfs_config *cfg, lfs_block_t block, lfs_off_t off,
                     const void *in, lfs_size_t length)
{
    esp_blockdev_handle_t dev = cfg->context;
    return dev->ops->write(dev, in, (uint64_t)block * PAGE + off, length) == ESP_OK ? 0 : LFS_ERR_IO;
}

static int fs_erase(const struct lfs_config *cfg, lfs_block_t block)
{
    esp_blockdev_handle_t dev = cfg->context;
    return dev->ops->erase(dev, (uint64_t)block * PAGE, PAGE) == ESP_OK ? 0 : LFS_ERR_IO;
}

static int fs_sync(const struct lfs_config *cfg)
{
    esp_blockdev_handle_t dev = cfg->context;
    return dev->ops->sync(dev) == ESP_OK ? 0 : LFS_ERR_IO;
}

static struct lfs_config configuration(esp_blockdev_handle_t dev)
{
    return (struct lfs_config){
        .context = dev, .read = fs_read, .prog = fs_prog, .erase = fs_erase, .sync = fs_sync,
        .read_size = dev->geometry.recommended_read_size,
        .prog_size = PAGE, .block_size = PAGE, .block_count = DISK_BYTES / PAGE,
        .cache_size = PAGE, .lookahead_size = 8192, .block_cycles = 512,
    };
}

static void pattern(uint8_t *data, unsigned file, size_t offset, size_t length)
{
    for (size_t i = 0; i < length; ++i) data[i] = (uint8_t)(file * 43U + (offset + i) * 17U + (offset + i) / PAGE);
}

static void seed_files(ramdisk_t *disk)
{
    lfs_t fs;
    struct lfs_config cfg = configuration(&disk->dev);
    assert(lfs_format(&fs, &cfg) == 0 && lfs_mount(&fs, &cfg) == 0);
    uint8_t data[FILE_BYTES];
    for (unsigned i = 0; i < FILE_COUNT; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "retained-%02u.bin", i);
        lfs_file_t file;
        pattern(data, i, 0, sizeof(data));
        assert(lfs_file_open(&fs, &file, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL) == 0);
        assert(lfs_file_write(&fs, &file, data, sizeof(data)) == sizeof(data));
        assert(lfs_file_close(&fs, &file) == 0);
    }
    assert(lfs_unmount(&fs) == 0 && sync_disk(&disk->dev) == ESP_OK);
}

static void verify_files(lfs_t *fs, bool with_new)
{
    uint8_t expected[PAGE], actual[PAGE];
    for (unsigned i = 0; i < FILE_COUNT; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "retained-%02u.bin", i);
        lfs_file_t file;
        assert(lfs_file_open(fs, &file, path, LFS_O_RDONLY) == 0);
        for (unsigned offset = 0; offset < FILE_BYTES; offset += PAGE) {
            pattern(expected, i, offset, sizeof(expected));
            assert(lfs_file_read(fs, &file, actual, sizeof(actual)) == sizeof(actual));
            assert(!memcmp(expected, actual, sizeof(actual)));
        }
        assert(lfs_file_read(fs, &file, actual, 1) == 0 && lfs_file_close(fs, &file) == 0);
    }
    if (with_new) {
        lfs_file_t file;
        assert(lfs_file_open(fs, &file, "new.bin", LFS_O_RDONLY) == 0);
        pattern(expected, 99, 0, 512);
        assert(lfs_file_read(fs, &file, actual, 512) == 512 && !memcmp(expected, actual, 512));
        assert(lfs_file_read(fs, &file, actual, 1) == 0 && lfs_file_close(fs, &file) == 0);
    }
}

static measurement_t first_allocation(const uint8_t *seed, bool small)
{
    ramdisk_t disk;
    initialize(&disk, seed);
    esp_blockdev_handle_t facade;
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    if (small) {
        assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_OK);
        assert(facade->geometry.read_size == 16 && facade->geometry.recommended_read_size == 16);
    }
    assert(facade->geometry.disk_size == DISK_BYTES && facade->geometry.write_size == PAGE &&
           facade->geometry.erase_size == PAGE && facade->geometry.recommended_write_size == PAGE);
    lfs_t fs;
    struct lfs_config cfg = configuration(facade);
    assert(lfs_mount(&fs, &cfg) == 0);
    struct lfs_fsinfo info;
    assert(lfs_fs_stat(&fs, &info) == 0 && info.block_size == PAGE && info.block_count == DISK_BYTES / PAGE);
    disk.full_bytes = disk.short_bytes = disk.full_reads = disk.short_reads = 0;
    uint8_t data[512];
    pattern(data, 99, 0, sizeof(data));
    lfs_file_t file;
    assert(lfs_file_open(&fs, &file, "new.bin", LFS_O_WRONLY | LFS_O_CREAT | LFS_O_EXCL) == 0);
    assert(lfs_file_write(&fs, &file, data, sizeof(data)) == sizeof(data));
    assert(lfs_file_sync(&fs, &file) == 0 && lfs_file_close(&fs, &file) == 0);
    measurement_t result = {.bytes = disk.full_bytes + disk.short_bytes,
        .full_reads = disk.full_reads, .short_reads = disk.short_reads};
    verify_files(&fs, true);
    assert(lfs_unmount(&fs) == 0 && facade->ops->release(facade) == ESP_OK);
    /* Reboot and remount with the original 2-KiB read configuration. */
    memcpy(disk.data, disk.durable, DISK_BYTES);
    disk.released = false;
    cfg = configuration(&disk.dev);
    assert(lfs_mount(&fs, &cfg) == 0);
    verify_files(&fs, true);
    assert(lfs_unmount(&fs) == 0);
    free(disk.data);
    free(disk.durable);
    assert(usbd_test_allocations == 0);
    return result;
}

static void callback_and_fallback(void)
{
    ramdisk_t disk;
    initialize(&disk, NULL);
    for (unsigned i = 0; i < DISK_BYTES; ++i) disk.data[i] = (uint8_t)(i * 29U + i / PAGE);
    esp_blockdev_handle_t facade;
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_OK);
    uint8_t out[32], full[PAGE];
    disk.fallback = true;
    assert(facade->ops->read(facade, out, sizeof(out), 0, 16) == ESP_OK);
    assert(disk.short_reads == 1 && disk.full_reads == 1 && !memcmp(out, disk.data, 16));
    unsigned small = disk.short_reads, pages = disk.full_reads;
    assert(facade->ops->read(facade, out, sizeof(out), 3U * PAGE + 16, sizeof(out)) == ESP_OK);
    assert(!memcmp(out, disk.data + 3U * PAGE + 16, sizeof(out)));
    assert(disk.short_reads == small && disk.full_reads == pages + 1);
    assert(facade->ops->read(facade, out, sizeof(out), 3U * PAGE + 64, 16) == ESP_OK);
    assert(disk.short_reads == small && disk.full_reads == pages + 1);
    disk.fail_slice = true;
    assert(facade->ops->read(facade, out, sizeof(out), 2U * PAGE, 16) == ESP_FAIL);
    disk.fail_slice = false;
    assert(facade->ops->erase(facade, 2U * PAGE, PAGE) == ESP_OK);
    unsigned calls = disk.short_reads + disk.full_reads;
    assert(facade->ops->read(facade, out, sizeof(out), 2U * PAGE + 16, 16) == ESP_OK);
    for (unsigned i = 0; i < 16; ++i) assert(out[i] == 0xff);
    assert(calls == disk.short_reads + disk.full_reads);
    memset(full, 0x47, sizeof(full));
    assert(facade->ops->write(facade, full, 2U * PAGE, PAGE) == ESP_OK);
    assert(facade->ops->read(facade, out, sizeof(out), 2U * PAGE + 16, 16) == ESP_OK);
    assert(!memcmp(out, full, 16));
    assert(facade->ops->read(facade, out, sizeof(out), 1, 16) == ESP_ERR_INVALID_SIZE);
    assert(facade->ops->read(facade, out, sizeof(out), DISK_BYTES, 16) == ESP_ERR_INVALID_SIZE);
    assert(facade->ops->read(facade, NULL, 0, DISK_BYTES, 0) == ESP_OK);
    assert(facade->ops->write(facade, full, 16, 16) == ESP_ERR_INVALID_SIZE);
    assert(facade->ops->erase(facade, 16, 16) == ESP_ERR_INVALID_SIZE);
    assert(facade->ops->release(facade) == ESP_OK);

    disk.released = false;
    fail_allocation = allocations + 2U; /* Struct succeeds; page-cache tag allocation fails. */
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    fail_allocation = 0;
    assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_ERR_NOT_SUPPORTED);
    assert(facade->geometry.read_size == PAGE && facade->geometry.recommended_read_size == PAGE);
    assert(facade->ops->release(facade) == ESP_OK && usbd_test_allocations == 0);
    free(disk.data);
    free(disk.durable);
}

/* The checkpoint blob remains opaque except for deliberately malformed wire
 * fixtures, which use the production schema constants and CRC implementation. */
#define CHECKPOINT_FILE_BYTES 8192U
typedef struct {
    uint8_t *image;
    uint8_t blob[USBD_ALLOCATOR_MAX_BLOB_BYTES];
    size_t bytes;
    struct lfs_lookahead cursor;
    uint8_t bitmap[USBD_ALLOCATOR_LOOKAHEAD_MAX];
} checkpoint_fixture_t;

typedef enum { EXTERNAL_NONE, EXTERNAL_CREATE, EXTERNAL_DELETE, EXTERNAL_REWRITE, EXTERNAL_RENAME } external_t;

static void write_named(lfs_t *fs, const char *path, unsigned content, bool create)
{
    lfs_file_t file;
    uint8_t data[PAGE];
    int flags = LFS_O_WRONLY | (create ? LFS_O_CREAT | LFS_O_EXCL : 0);
    assert(lfs_file_open(fs, &file, path, flags) == 0);
    for (unsigned offset = 0; offset < CHECKPOINT_FILE_BYTES; offset += sizeof(data)) {
        pattern(data, content, offset, sizeof(data));
        assert(lfs_file_write(fs, &file, data, sizeof(data)) == sizeof(data));
    }
    assert(lfs_file_sync(fs, &file) == 0 && lfs_file_close(fs, &file) == 0);
}

static void verify_named(lfs_t *fs, const char *path, unsigned content)
{
    lfs_file_t file;
    uint8_t expected[PAGE], actual[PAGE];
    assert(lfs_file_open(fs, &file, path, LFS_O_RDONLY) == 0);
    for (unsigned offset = 0; offset < CHECKPOINT_FILE_BYTES; offset += sizeof(actual)) {
        pattern(expected, content, offset, sizeof(expected));
        assert(lfs_file_read(fs, &file, actual, sizeof(actual)) == sizeof(actual));
        assert(!memcmp(expected, actual, sizeof(actual)));
    }
    assert(lfs_file_read(fs, &file, actual, 1) == 0 && lfs_file_close(fs, &file) == 0);
}

static void verify_checkpoint_files(lfs_t *fs, external_t change, bool with_new)
{
    verify_files(fs, false);
    if (change == EXTERNAL_DELETE || change == EXTERNAL_RENAME) {
        struct lfs_info info;
        assert(lfs_stat(fs, "checkpoint-owned.bin", &info) == LFS_ERR_NOENT);
        if (change == EXTERNAL_RENAME) verify_named(fs, "external-renamed.bin", 42);
    } else {
        verify_named(fs, "checkpoint-owned.bin", change == EXTERNAL_REWRITE ? 43 : 42);
    }
    if (change == EXTERNAL_CREATE) verify_named(fs, "external-created.bin", 55);
    if (with_new) verify_named(fs, "checkpoint-new.bin", 99);
}

static void cursor_equal(const lfs_t *fs, const struct lfs_lookahead *cursor, const uint8_t *bitmap)
{
    assert(fs->lookahead.start == cursor->start && fs->lookahead.size == cursor->size &&
           fs->lookahead.next == cursor->next && fs->lookahead.ckpoint == cursor->ckpoint);
    assert(!memcmp(fs->lookahead.buffer, bitmap, fs->cfg->lookahead_size));
}

static void make_checkpoint(const uint8_t *seed, checkpoint_fixture_t *fixture)
{
    ramdisk_t disk;
    initialize(&disk, seed);
    esp_blockdev_handle_t facade;
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_OK);
    lfs_t fs;
    struct lfs_config cfg = configuration(facade);
    assert(lfs_mount(&fs, &cfg) == 0);
    size_t required = 0;
    /* A fresh mount has no known allocator window; export must not scan it. */
    assert(usbd_lfs_allocator_export(&fs, NULL, 0, &required) < 0);
    write_named(&fs, "checkpoint-owned.bin", 42, true);
    assert(facade->ops->sync(facade) == ESP_OK);
    assert(fs.lookahead.next > 0 && fs.lookahead.next < fs.lookahead.size);
    fixture->cursor = fs.lookahead;
    memcpy(fixture->bitmap, fs.lookahead.buffer, cfg.lookahead_size);
    assert(usbd_lfs_allocator_export(&fs, NULL, 0, &required) == 0);
    assert(required == USBD_ALLOCATOR_HEADER_BYTES + cfg.lookahead_size && required <= sizeof(fixture->blob));
    assert(usbd_lfs_allocator_export(&fs, fixture->blob, required - 1, &fixture->bytes) < 0);
    assert(usbd_lfs_allocator_export(&fs, fixture->blob, sizeof(fixture->blob), &fixture->bytes) == 0);
    assert(fixture->bytes == required && usbd_allocator_blob_valid(fixture->blob, fixture->bytes));
    cursor_equal(&fs, &fixture->cursor, fixture->bitmap);
    assert(lfs_unmount(&fs) == 0 && facade->ops->release(facade) == ESP_OK);
    fixture->image = malloc(DISK_BYTES);
    assert(fixture->image);
    memcpy(fixture->image, disk.durable, DISK_BYTES);
    free(disk.data);
    free(disk.durable);
    assert(usbd_test_allocations == 0);
}

static void external_change(ramdisk_t *disk, external_t change)
{
    if (change == EXTERNAL_NONE) return;
    lfs_t fs;
    struct lfs_config cfg = configuration(&disk->dev);
    assert(lfs_mount(&fs, &cfg) == 0);
    switch (change) {
    case EXTERNAL_CREATE: write_named(&fs, "external-created.bin", 55, true); break;
    case EXTERNAL_DELETE: assert(lfs_remove(&fs, "checkpoint-owned.bin") == 0); break;
    case EXTERNAL_REWRITE: write_named(&fs, "checkpoint-owned.bin", 43, false); break;
    case EXTERNAL_RENAME: assert(lfs_rename(&fs, "checkpoint-owned.bin", "external-renamed.bin") == 0); break;
    default: assert(false);
    }
    assert(lfs_unmount(&fs) == 0 && sync_disk(&disk->dev) == ESP_OK);
}

static measurement_t use_checkpoint(const checkpoint_fixture_t *fixture, const uint8_t *blob,
                                     size_t bytes, bool accepted, external_t change)
{
    ramdisk_t disk;
    initialize(&disk, fixture->image);
    external_change(&disk, change);
    esp_blockdev_handle_t facade;
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_OK);
    lfs_t fs;
    struct lfs_config cfg = configuration(facade);
    assert(lfs_mount(&fs, &cfg) == 0);
    struct lfs_lookahead before = fs.lookahead;
    uint8_t bitmap[USBD_ALLOCATOR_LOOKAHEAD_MAX];
    memcpy(bitmap, fs.lookahead.buffer, cfg.lookahead_size);
    disk.full_bytes = disk.short_bytes = disk.full_reads = disk.short_reads = 0;
    ctz_traversals = 0;
    if (blob) {
        int err = usbd_lfs_allocator_import(&fs, blob, bytes);
        if (accepted) {
            assert(err == 0);
            cursor_equal(&fs, &fixture->cursor, fixture->bitmap);
        } else {
            assert(err < 0);
            cursor_equal(&fs, &before, bitmap);
        }
    }
    write_named(&fs, "checkpoint-new.bin", 99, true);
    measurement_t measured = {.bytes = disk.full_bytes + disk.short_bytes,
        .full_reads = disk.full_reads, .short_reads = disk.short_reads, .ctz_traversals = ctz_traversals};
    verify_checkpoint_files(&fs, change, true);
    assert(lfs_unmount(&fs) == 0 && facade->ops->release(facade) == ESP_OK);
    /* Power-cycle into the old 2-KiB geometry and verify every byte again. */
    memcpy(disk.data, disk.durable, DISK_BYTES);
    disk.released = false;
    cfg = configuration(&disk.dev);
    assert(lfs_mount(&fs, &cfg) == 0);
    verify_checkpoint_files(&fs, change, true);
    assert(lfs_unmount(&fs) == 0);
    free(disk.data);
    free(disk.durable);
    assert(usbd_test_allocations == 0);
    return measured;
}

static void unsafe_state_rejection(const checkpoint_fixture_t *fixture)
{
    ramdisk_t disk;
    initialize(&disk, fixture->image);
    esp_blockdev_handle_t facade;
    assert(usbd_storage_blockdev_wrap(&disk.dev, 64U * 1024U, &facade) == ESP_OK);
    assert(usbd_storage_blockdev_enable_small_reads(facade, read_slice, 16) == ESP_OK);
    lfs_t fs;
    struct lfs_config cfg = configuration(facade);
    assert(lfs_mount(&fs, &cfg) == 0);
    assert(usbd_lfs_allocator_import(&fs, fixture->blob, fixture->bytes) == 0);
    size_t bytes = 0;
    lfs_file_t open_file;
    assert(lfs_file_open(&fs, &open_file, "checkpoint-owned.bin", LFS_O_RDONLY) == 0);
    assert(usbd_lfs_allocator_export(&fs, NULL, 0, &bytes) < 0);
    assert(usbd_lfs_allocator_import(&fs, fixture->blob, fixture->bytes) < 0);
    assert(lfs_file_close(&fs, &open_file) == 0);
    lfs_cache_t pcache = fs.pcache;
    fs.pcache.block = 0;
    assert(usbd_lfs_allocator_export(&fs, NULL, 0, &bytes) < 0);
    assert(usbd_lfs_allocator_import(&fs, fixture->blob, fixture->bytes) < 0);
    fs.pcache = pcache;
    lfs_gstate_t *states[] = {&fs.gstate, &fs.gdisk, &fs.gdelta};
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        lfs_gstate_t clean = *states[i];
        states[i]->tag = 1; /* Pending recovery/global-state deltas are ineligible. */
        assert(usbd_lfs_allocator_export(&fs, NULL, 0, &bytes) < 0);
        assert(usbd_lfs_allocator_import(&fs, fixture->blob, fixture->bytes) < 0);
        *states[i] = clean;
    }
    uint8_t bitmap[USBD_ALLOCATOR_LOOKAHEAD_MAX];
    memcpy(bitmap, fs.lookahead.buffer, cfg.lookahead_size);
    memset(fs.lookahead.buffer, 0xff, cfg.lookahead_size);
    unsigned free_bits = 0;
    for (lfs_block_t i = fs.lookahead.next; i < fs.lookahead.size && free_bits < USBD_ALLOCATOR_MIN_FREE - 1; ++i) {
        if (!(bitmap[i / 8] & (1U << (i % 8)))) {
            fs.lookahead.buffer[i / 8] &= (uint8_t)~(1U << (i % 8));
            ++free_bits;
        }
    }
    assert(free_bits == USBD_ALLOCATOR_MIN_FREE - 1);
    assert(usbd_lfs_allocator_export(&fs, NULL, 0, &bytes) == LFS_ERR_NOSPC);
    memcpy(fs.lookahead.buffer, bitmap, cfg.lookahead_size);
    cursor_equal(&fs, &fixture->cursor, fixture->bitmap);
    assert(lfs_unmount(&fs) == 0 && facade->ops->release(facade) == ESP_OK);
    free(disk.data);
    free(disk.durable);
}

static void checkpoint_tests(const uint8_t *seed)
{
    checkpoint_fixture_t fixture;
    make_checkpoint(seed, &fixture);
    measurement_t stock = use_checkpoint(&fixture, NULL, 0, false, EXTERNAL_NONE);
    measurement_t cached = use_checkpoint(&fixture, fixture.blob, fixture.bytes, true, EXTERNAL_NONE);
    assert(stock.ctz_traversals >= FILE_COUNT && cached.ctz_traversals == 0);
    assert(cached.bytes < stock.bytes && cached.full_reads + cached.short_reads < stock.full_reads + stock.short_reads);
    uint8_t damaged[USBD_ALLOCATOR_MAX_BLOB_BYTES];
    const size_t truncated[] = {0, 1, USBD_ALLOCATOR_HEADER_BYTES - 1, fixture.bytes - 1};
    for (unsigned i = 0; i < sizeof(truncated) / sizeof(truncated[0]); ++i)
        (void)use_checkpoint(&fixture, fixture.blob, truncated[i], false, EXTERNAL_NONE);
    const size_t corrupt[] = {0, USBD_ALLOCATOR_HASH_OFFSET, USBD_ALLOCATOR_HEADER_BYTES, fixture.bytes - 1};
    for (unsigned i = 0; i < sizeof(corrupt) / sizeof(corrupt[0]); ++i) {
        memcpy(damaged, fixture.blob, fixture.bytes);
        damaged[corrupt[i]] ^= 0x40;
        (void)use_checkpoint(&fixture, damaged, fixture.bytes, false, EXTERNAL_NONE);
    }
    /* Valid CRC with an incompatible geometry must not install allocator state. */
    memcpy(damaged, fixture.blob, fixture.bytes);
    usbd_allocator_put32(damaged + 24, PAGE * 2U);
    usbd_allocator_put32(damaged + USBD_ALLOCATOR_CRC_OFFSET, usbd_allocator_crc(damaged, fixture.bytes));
    assert(usbd_allocator_blob_valid(damaged, fixture.bytes));
    (void)use_checkpoint(&fixture, damaged, fixture.bytes, false, EXTERNAL_NONE);
    /* Exercise SHA-256 comparison independently from the CRC guard. */
    memcpy(damaged, fixture.blob, fixture.bytes);
    damaged[USBD_ALLOCATOR_HASH_OFFSET] ^= 1;
    usbd_allocator_put32(damaged + USBD_ALLOCATOR_CRC_OFFSET, usbd_allocator_crc(damaged, fixture.bytes));
    (void)use_checkpoint(&fixture, damaged, fixture.bytes, false, EXTERNAL_NONE);
    /* A conservative but insufficient 63-free-block window is CRC-valid. */
    memcpy(damaged, fixture.blob, fixture.bytes);
    uint32_t next = usbd_allocator_get32(damaged + 68), size = usbd_allocator_get32(damaged + 64);
    memset(damaged + USBD_ALLOCATOR_HEADER_BYTES, 0xff, fixture.bytes - USBD_ALLOCATOR_HEADER_BYTES);
    unsigned free_bits = 0;
    for (uint32_t i = next; i < size && free_bits < USBD_ALLOCATOR_MIN_FREE - 1; ++i) {
        if (!(fixture.bitmap[i / 8] & (1U << (i % 8)))) {
            damaged[USBD_ALLOCATOR_HEADER_BYTES + i / 8] &= (uint8_t)~(1U << (i % 8));
            ++free_bits;
        }
    }
    assert(free_bits == USBD_ALLOCATOR_MIN_FREE - 1);
    usbd_allocator_put32(damaged + 76, free_bits);
    usbd_allocator_put32(damaged + USBD_ALLOCATOR_CRC_OFFSET, usbd_allocator_crc(damaged, fixture.bytes));
    (void)use_checkpoint(&fixture, damaged, fixture.bytes, false, EXTERNAL_NONE);
    for (external_t change = EXTERNAL_CREATE; change <= EXTERNAL_RENAME; ++change)
        (void)use_checkpoint(&fixture, fixture.blob, fixture.bytes, false, change);
    unsafe_state_rejection(&fixture);
    printf("Actual LittleFS checkpoint: import+8KiB first write source bytes %llu -> %llu, reads %u -> %u, CTZ traversals %u -> %u; stale/corrupt/unsafe states rejected with retained data/remount verified\n",
           (unsigned long long)stock.bytes, (unsigned long long)cached.bytes,
           stock.full_reads + stock.short_reads, cached.full_reads + cached.short_reads,
           stock.ctz_traversals, cached.ctz_traversals);
    free(fixture.image);
}

int main(void)
{
    ctz_symbol = usbd_allocator_test_ctz_symbol();
    ramdisk_t seed;
    initialize(&seed, NULL);
    seed_files(&seed);
    measurement_t before = first_allocation(seed.durable, false);
    measurement_t after = first_allocation(seed.durable, true);
    assert(before.full_reads > 100 && after.short_reads > 100);
    assert(after.bytes < before.bytes / 8U);
    checkpoint_tests(seed.durable);
    callback_and_fallback();
    free(seed.data);
    free(seed.durable);
    printf("Actual LittleFS allocator: requested read bytes %llu -> %llu; small reads %u; retained/new files byte-identical after original-geometry remount\n",
           (unsigned long long)before.bytes, (unsigned long long)after.bytes, after.short_reads);
    return 0;
}
