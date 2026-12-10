// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_image.h"
#include "esp_heap_caps.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int usbd_test_fail_allocation;
int usbd_test_allocations;
static bool fail_write;
static bool fail_sync;
static bool fail_unlink;
static int fail_after_fsync_fd = -1;
static int write_error = EIO;
static unsigned short_writes;
static ssize_t bytes_before_failure = -1;
static size_t observed_write_bytes;
static unsigned observed_write_calls;
static off_t observed_first_offset;

static ssize_t checked_write(int fd, const void *data, size_t size, off_t offset, bool positioned)
{
    if (fail_write || bytes_before_failure == 0) {
        errno = write_error;
        return -1;
    }
    if (bytes_before_failure > 0 && size > (size_t)bytes_before_failure) {
        size = (size_t)bytes_before_failure;
    }
    if (short_writes) {
        --short_writes;
        if (size > 7) size = 7;
    }
    ssize_t n = positioned ? pwrite(fd, data, size, offset) : write(fd, data, size);
    if (n > 0) {
        if (!observed_write_calls) observed_first_offset = offset;
        ++observed_write_calls;
        observed_write_bytes += (size_t)n;
        if (bytes_before_failure > 0) bytes_before_failure -= n;
    }
    return n;
}

ssize_t usbd_test_pwrite(int fd, const void *data, size_t size, off_t offset)
{
    return checked_write(fd, data, size, offset, true);
}

ssize_t usbd_test_write(int fd, const void *data, size_t size)
{
    return checked_write(fd, data, size, lseek(fd, 0, SEEK_CUR), false);
}

int usbd_test_unlink(const char *path)
{
    if (fail_unlink) {
        errno = EIO;
        return -1;
    }
    return unlink(path);
}

int usbd_test_fsync(int fd)
{
    if (fail_sync) {
        errno = EIO;
        return -1;
    }
    int result = fsync(fd);
    if (result == 0 && fd == fail_after_fsync_fd) {
        fail_after_fsync_fd = -1;
        errno = EIO;
        return -1;
    }
    return result;
}

static void observe_writes(void)
{
    observed_write_bytes = 0;
    observed_write_calls = 0;
    observed_first_offset = -1;
}

static void name(char *out, size_t size, const char *root, const char *suffix)
{
    int n = snprintf(out, size, "%s/%s", root, suffix);
    assert(n > 0 && (size_t)n < size);
}

/* This minimal BPB is a validation fixture; production formatting uses FatFS. */
static void seed_boot(usbd_image_t *image)
{
    uint8_t boot[512] = {0xeb};
    boot[12] = 2; /* 512 bytes per sector, little endian. */
    boot[13] = 8;
    boot[14] = 1;
    boot[16] = 2;
    boot[18] = 2; /* 512 root entries. */
    boot[20] = 32; /* 8192 sectors. */
    boot[21] = 0xf8;
    boot[22] = 3;
    memcpy(boot + 54, "IGNORED ", 8); /* The informational type marker is optional. */
    boot[510] = 0x55;
    boot[511] = 0xaa;
    assert(usbd_image_write(image, 0, boot, sizeof(boot)) == ESP_OK);
    assert(usbd_image_validate_fat(image) == ESP_OK);
}

static bool exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

static void test_mbr(usbd_image_t *image)
{
    uint8_t bpb[512], mbr[512] = {0}, readback[512];
    assert(usbd_image_read(image, 0, bpb, sizeof(bpb)) == ESP_OK);
    bpb[20] = 16; /* 4096 FAT sectors inside a 6144-sector partition. */
    const uint64_t start = 2048U * 512U;
    assert(usbd_image_write(image, start, bpb, sizeof(bpb)) == ESP_OK);
    mbr[446 + 4] = 0x01;
    mbr[446 + 9] = 8; /* Start LBA 2048. */
    mbr[446 + 13] = 24; /* Length 6144 sectors, ending at the disk boundary. */
    mbr[510] = 0x55;
    mbr[511] = 0xaa;
    assert(usbd_image_write(image, 0, mbr, sizeof(mbr)) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK);
    assert(usbd_image_validate_fat(image) == ESP_OK);

    memset(mbr + 446 + 12, 0xff, 4); /* The range must not overflow the disk. */
    assert(usbd_image_write(image, 0, mbr, sizeof(mbr)) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK);
    assert(usbd_image_validate_fat(image) == ESP_ERR_INVALID_RESPONSE);
    assert(usbd_image_read(image, 0, readback, sizeof(readback)) == ESP_OK);
    assert(!memcmp(mbr, readback, sizeof(mbr)));

    memset(mbr + 446 + 12, 0, 4);
    mbr[446 + 13] = 24;
    bpb[12] = 16; /* An invalid 4096-byte BPB cannot change the sector size. */
    assert(usbd_image_write(image, 0, mbr, sizeof(mbr)) == ESP_OK);
    assert(usbd_image_write(image, start, bpb, sizeof(bpb)) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK);
    assert(usbd_image_validate_fat(image) == ESP_ERR_INVALID_RESPONSE);
    assert(usbd_image_read(image, start, readback, sizeof(readback)) == ESP_OK);
    assert(!memcmp(bpb, readback, sizeof(bpb)));
    seed_boot(image);
}

/* Discard process state without invoking production sync, emulating interruption
 * at the injected write/barrier boundary. No file repair occurs in this helper. */
static void power_cut(usbd_image_t *image)
{
    if (image->log_fd >= 0) assert(close(image->log_fd) == 0);
    if (image->fd >= 0) assert(close(image->fd) == 0);
    heap_caps_free(image->buffer);
    memset(image, 0, sizeof(*image));
    image->fd = image->log_fd = -1;
}

static void reopen(usbd_image_t *image, const char *path)
{
    bool created;
    assert(usbd_image_open(image, path, 4U * 1024U * 1024U, USBD_IMAGE_SPACE_UNKNOWN, &created) == ESP_OK);
    assert(!created);
}

static void expect_chunk(usbd_image_t *image, uint64_t base, const uint8_t *expected)
{
    uint8_t actual[USBD_IMAGE_CHUNK_BYTES];
    assert(usbd_image_read(image, base, actual, sizeof(actual)) == ESP_OK);
    assert(!memcmp(expected, actual, sizeof(actual)));
}

static void test_overlay(usbd_image_t *image)
{
    uint8_t expected[USBD_IMAGE_CHUNK_BYTES], acknowledged[USBD_IMAGE_CHUNK_BYTES];
    for (size_t i = 0; i < sizeof(expected); ++i) expected[i] = (uint8_t)(i * 19U + 3U);
    const uint64_t base = 3U * USBD_IMAGE_CHUNK_BYTES;
    char volume[192], path[224], log[224];
    snprintf(volume, sizeof(volume), "%s", image->path);
    name(path, sizeof(path), volume, "000/03.bin");
    name(log, sizeof(log), volume, "000/03.log");
    assert(usbd_image_write(image, base, expected, sizeof(expected)) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK && image->log_records == 128);
    /* Establish a compacted base before exercising smaller overlay updates. */
    assert(usbd_image_write(image, base, expected, 1) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK && !exists(log));

    /* Partial-sector/out-of-order edits preserve all untouched bytes. */
    memset(expected + 48U * 1024U + 7U, 0xa6, 1024);
    assert(usbd_image_write(image, base + 48U * 1024U + 7U,
                             expected + 48U * 1024U + 7U, 1024) == ESP_OK);
    memset(expected + 32U * 1024U + 3U, 0x5b, 17);
    assert(usbd_image_write(image, base + 32U * 1024U + 3U,
                             expected + 32U * 1024U + 3U, 17) == ESP_OK);
    observe_writes();
    assert(usbd_image_sync(image) == ESP_OK);
    assert(observed_write_bytes == 4U * USBD_IMAGE_LOG_RECORD_BYTES);
    expect_chunk(image, base, expected);
    power_cut(image);
    reopen(image, volume);
    expect_chunk(image, base, expected);

    /* A partial append/ENOSPC never discards acknowledged records. */
    memset(expected + 60U * 1024U + 11U, 0x27, 99);
    assert(usbd_image_write(image, base + 60U * 1024U + 11U,
                             expected + 60U * 1024U + 11U, 99) == ESP_OK);
    bytes_before_failure = 37;
    write_error = ENOSPC;
    assert(usbd_image_sync(image) == ESP_FAIL && image->dirty);
    bytes_before_failure = -1;
    write_error = EIO;
    observe_writes();
    assert(usbd_image_sync(image) == ESP_OK);
    assert(observed_write_bytes == USBD_IMAGE_LOG_RECORD_BYTES);
    expect_chunk(image, base, expected);

    /* Successful writes followed by a failed fsync must also remain dirty. */
    memset(expected + 45U * 1024U + 13U, 0xd9, 101);
    assert(usbd_image_write(image, base + 45U * 1024U + 13U,
                             expected + 45U * 1024U + 13U, 101) == ESP_OK);
    fail_sync = true;
    assert(usbd_image_sync(image) == ESP_FAIL && image->dirty);
    fail_sync = false;
    assert(usbd_image_sync(image) == ESP_OK && !image->dirty);
    expect_chunk(image, base, expected);

    /* Fill the bounded log using repeated absolute sector values. */
    while (image->log_records < USBD_IMAGE_LOG_RECORDS) {
        ++expected[0];
        assert(usbd_image_write(image, base, expected, 1) == ESP_OK);
        assert(usbd_image_sync(image) == ESP_OK);
    }
    memcpy(acknowledged, expected, sizeof(expected));
    expected[3] ^= 0x11;
    assert(usbd_image_write(image, base + 3, expected + 3, 1) == ESP_OK);
    bytes_before_failure = 37;
    assert(usbd_image_sync(image) == ESP_FAIL && exists(log));
    bytes_before_failure = -1;
    power_cut(image);
    reopen(image, volume);
    expect_chunk(image, base, acknowledged);
    memcpy(expected, acknowledged, sizeof(expected));

    /* Interruption before atomic commit (including multi-sector updates that
     * touch sectors absent from the old log) must never tear the shard. */
    char tmp[224], bak[224];
    name(tmp, sizeof(tmp), volume, "000/03.tmp");
    name(bak, sizeof(bak), volume, "000/03.bak");
    expected[6] ^= 0x22;
    expected[USBD_IMAGE_SECTOR_BYTES + 6] ^= 0x33; /* sector 1: not in old log */
    assert(usbd_image_write(image, base + 6, expected + 6, 1) == ESP_OK);
    assert(usbd_image_write(image, base + USBD_IMAGE_SECTOR_BYTES + 6,
                            expected + USBD_IMAGE_SECTOR_BYTES + 6, 1) == ESP_OK);
    fail_sync = true;
    assert(usbd_image_sync(image) == ESP_FAIL && exists(log) && !exists(tmp) && !exists(bak));
    fail_sync = false;
    power_cut(image);
    reopen(image, volume);
    expect_chunk(image, base, acknowledged);
    memcpy(expected, acknowledged, sizeof(expected));

    /* Multi-sector compaction with unlink(.bak) failure commits atomically and
     * retries .bak retirement cleanly on sync or after power cut. */
    expected[8] ^= 0x44;
    expected[USBD_IMAGE_SECTOR_BYTES + 8] ^= 0x55;
    assert(usbd_image_write(image, base + 8, expected + 8, 1) == ESP_OK);
    assert(usbd_image_write(image, base + USBD_IMAGE_SECTOR_BYTES + 8,
                            expected + USBD_IMAGE_SECTOR_BYTES + 8, 1) == ESP_OK);
    fail_unlink = true;
    assert(usbd_image_sync(image) == ESP_FAIL && image->dirty && image->log_fd < 0 && !exists(log) && exists(bak));
    expect_chunk(image, base, expected);
    fail_unlink = false;
    assert(usbd_image_sync(image) == ESP_OK && !exists(log) && !exists(bak) && !exists(tmp));
    int raw = open(path, O_RDONLY);
    assert(raw >= 0);
    assert(pread(raw, acknowledged, sizeof(acknowledged), 0) == sizeof(acknowledged));
    assert(!memcmp(expected, acknowledged, sizeof(expected)) && close(raw) == 0);
    power_cut(image);
    reopen(image, volume);
    expect_chunk(image, base, expected);

    /* Crash recovery between rename(.log, .bak) and rename(.tmp, .bin) finishes
     * the atomic commit cleanly on reopen. */
    uint8_t next[USBD_IMAGE_CHUNK_BYTES];
    memcpy(next, expected, sizeof(next));
    next[12] ^= 0x77;
    next[USBD_IMAGE_SECTOR_BYTES + 12] ^= 0x88;
    power_cut(image);
    int fd_tmp = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0664);
    assert(fd_tmp >= 0 && pwrite(fd_tmp, next, sizeof(next), 0) == sizeof(next) && close(fd_tmp) == 0);
    int fd_bak = open(bak, O_WRONLY | O_CREAT | O_TRUNC, 0664);
    assert(fd_bak >= 0 && close(fd_bak) == 0);
    reopen(image, volume);
    expect_chunk(image, base, next);
    assert(!exists(tmp) && !exists(bak));
    memcpy(expected, next, sizeof(expected));

    /* Failed fsync followed by usbd_image_close must not commit unACKed log data. */
    uint8_t unacked = expected[20] ^ 0x99;
    assert(usbd_image_write(image, base + 20, &unacked, 1) == ESP_OK);
    fail_sync = true;
    assert(usbd_image_close(image) == ESP_FAIL);
    fail_sync = false;
    reopen(image, volume);
    expect_chunk(image, base, expected);
}

static void test_log_recovery(usbd_image_t *image)
{
    char volume[192], log[224];
    snprintf(volume, sizeof(volume), "%s", image->path);
    const uint64_t base = 7U * USBD_IMAGE_CHUNK_BYTES;
    uint8_t data[1024], actual[1024], original[2U * USBD_IMAGE_LOG_RECORD_BYTES];
    memset(data, 0x6a, sizeof(data));
    assert(usbd_image_write(image, base, data, sizeof(data)) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK);
    name(log, sizeof(log), volume, "000/07.log");
    power_cut(image);
    int raw = open(log, O_RDWR);
    assert(raw >= 0 && pread(raw, original, sizeof(original), 0) == sizeof(original));

    /* A complete bad final record is corruption, not a recoverable torn tail. */
    uint8_t bad = original[USBD_IMAGE_LOG_RECORD_BYTES + 512] ^ 1U;
    assert(pwrite(raw, &bad, 1, USBD_IMAGE_LOG_RECORD_BYTES + 512) == 1);
    reopen(image, volume);
    assert(usbd_image_read(image, base, actual, sizeof(actual)) == ESP_ERR_INVALID_RESPONSE);
    power_cut(image);
    uint8_t preserved;
    assert(pread(raw, &preserved, 1, USBD_IMAGE_LOG_RECORD_BYTES + 512) == 1 && preserved == bad);
    assert(pwrite(raw, original, sizeof(original), 0) == sizeof(original));
    bad = 128;
    assert(pwrite(raw, &bad, 1, 8) == 1); /* Out-of-shard address in the first record. */
    reopen(image, volume);
    assert(usbd_image_read(image, base, actual, sizeof(actual)) == ESP_ERR_INVALID_RESPONSE);
    power_cut(image);
    assert(pread(raw, &preserved, 1, 8) == 1 && preserved == 128);
    assert(pwrite(raw, original, sizeof(original), 0) == sizeof(original));

    /* An incomplete final append is ignored on read and repaired only before
     * the next append; all complete prior records remain byte-identical. */
    assert(pwrite(raw, original, 700, sizeof(original)) == 700);
    reopen(image, volume);
    assert(usbd_image_read(image, base, actual, sizeof(actual)) == ESP_OK && !memcmp(actual, data, sizeof(data)));
    struct stat st;
    assert(fstat(raw, &st) == 0 && st.st_size == sizeof(original) + 700);
    data[6] ^= 0x14;
    assert(usbd_image_write(image, base + 6, data + 6, 1) == ESP_OK);
    assert(usbd_image_sync(image) == ESP_OK);
    assert(fstat(raw, &st) == 0 && st.st_size == sizeof(original) + USBD_IMAGE_LOG_RECORD_BYTES);
    uint8_t prefix[sizeof(original)];
    assert(pread(raw, prefix, sizeof(prefix), 0) == sizeof(prefix));
    assert(!memcmp(prefix, original, sizeof(prefix)) && close(raw) == 0);
    power_cut(image);
    reopen(image, volume);
    assert(usbd_image_read(image, base, actual, sizeof(actual)) == ESP_OK && !memcmp(actual, data, sizeof(data)));

    name(log, sizeof(log), volume, "000/08.log");
    raw = open(log, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(raw >= 0 && write(raw, "foreign user data", 17) == 17 && close(raw) == 0);
    assert(usbd_image_read(image, 8U * USBD_IMAGE_CHUNK_BYTES, actual, 1) == ESP_ERR_INVALID_RESPONSE);
    assert(usbd_image_write(image, 8U * USBD_IMAGE_CHUNK_BYTES, data, 1) == ESP_ERR_INVALID_RESPONSE);
    power_cut(image);
    raw = open(log, O_RDONLY);
    assert(raw >= 0 && read(raw, actual, 17) == 17 && !memcmp(actual, "foreign user data", 17));
    assert(close(raw) == 0);
    reopen(image, volume);
}

static void test_manifest_upgrade(const char *root)
{
    char volume[192], manifest_path[224], log[224], pending[224];
    name(volume, sizeof(volume), root, "legacy");
    name(manifest_path, sizeof(manifest_path), volume, "manifest.bin");
    name(log, sizeof(log), volume, "000/00.log");
    name(pending, sizeof(pending), volume, "manifest.upgrade");
    usbd_image_t image;
    bool created;
    assert(usbd_image_open(&image, volume, 4U * 1024U * 1024U, 64U * 1024U * 1024U, &created) == ESP_OK && created);
    seed_boot(&image);
    /* Build a genuine legacy base-only fixture, then encode its v1 manifest. */
    assert(pwrite(image.fd, image.buffer, USBD_IMAGE_CHUNK_BYTES, 0) == USBD_IMAGE_CHUNK_BYTES);
    assert(fsync(image.fd) == 0);
    image.dirty = false;
    image.dirty_sectors[0] = image.dirty_sectors[1] = 0;
    assert(usbd_image_commit(&image) == ESP_OK && image.manifest_version == 2);
    assert(usbd_image_close(&image) == ESP_OK);
    int fd = open(manifest_path, O_RDWR);
    uint8_t legacy[32], check[32];
    assert(fd >= 0 && pread(fd, legacy, sizeof(legacy), 0) == sizeof(legacy));
    legacy[8] = 1;
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < 28; ++i) {
        crc ^= legacy[i];
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0);
    }
    crc = ~crc;
    for (unsigned i = 0; i < 4; ++i) legacy[28 + i] = (uint8_t)(crc >> (8U * i));
    assert(pwrite(fd, legacy, sizeof(legacy), 0) == sizeof(legacy) && fsync(fd) == 0);
    reopen(&image, volume);
    assert(image.manifest_version == 1 && usbd_image_validate_fat(&image) == ESP_OK);
    assert(!exists(log) && !exists(pending));
    uint8_t value = 0xc7;
    assert(usbd_image_write(&image, 1234, &value, 1) == ESP_OK);
    fail_write = true;
    assert(usbd_image_sync(&image) == ESP_FAIL && image.manifest_version == 1 && image.dirty);
    fail_write = false;
    assert(pread(fd, check, sizeof(check), 0) == sizeof(check) && !memcmp(check, legacy, sizeof(check)));
    assert(!exists(log) && !exists(pending));
    fail_sync = true;
    assert(usbd_image_sync(&image) == ESP_FAIL && image.manifest_version == 1);
    fail_sync = false;
    assert(pread(fd, check, sizeof(check), 0) == sizeof(check) && !memcmp(check, legacy, sizeof(check)));
    assert(!exists(log) && !exists(pending));
    assert(usbd_image_sync(&image) == ESP_OK && image.manifest_version == 2 && exists(log));
    assert(close(fd) == 0);
    power_cut(&image);
    reopen(&image, volume);
    uint8_t actual;
    assert(image.manifest_version == 2 && usbd_image_validate_fat(&image) == ESP_OK);
    assert(usbd_image_read(&image, 1234, &actual, 1) == ESP_OK && actual == value);
    assert(usbd_image_close(&image) == ESP_OK);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const uint64_t mib = 1024U * 1024U;
    const uint64_t bytes = 4U * mib;
    char path[192], other[256];
    name(path, sizeof(path), argv[1], "udisk");
    name(other, sizeof(other), argv[1], "retained-user-data.bin");
    int user = open(other, O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(user >= 0 && write(user, "retained", 8) == 8);

    usbd_image_t image;
    bool created = false;
    short_writes = 3;
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_OK && created);
    assert(!exists(path));
    assert(usbd_image_validate_fat(&image) == ESP_ERR_INVALID_RESPONSE);
    seed_boot(&image);
    uint8_t undersized_fat = 1;
    assert(usbd_image_write(&image, 22, &undersized_fat, 1) == ESP_OK);
    assert(usbd_image_validate_fat(&image) == ESP_ERR_INVALID_RESPONSE);
    seed_boot(&image);

    /* Exercise a partial-sector write across both a shard and group boundary. */
    uint8_t sent[1024], received[1024];
    for (size_t i = 0; i < sizeof(sent); ++i) sent[i] = (uint8_t)(i * 31U + 7U);
    uint64_t boundary = 16U * USBD_IMAGE_CHUNK_BYTES - 300U;
    assert(usbd_image_write(&image, boundary, sent, sizeof(sent)) == ESP_OK);
    assert(usbd_image_read(&image, boundary, received, sizeof(received)) == ESP_OK);
    assert(!memcmp(sent, received, sizeof(sent)));
    assert(usbd_image_write(&image, UINT64_MAX, sent, sizeof(sent)) == ESP_ERR_INVALID_ARG);
    assert(usbd_image_read(&image, bytes - 1, received, 2) == ESP_ERR_INVALID_ARG);
    assert(usbd_image_read(&image, bytes, NULL, 0) == ESP_OK);
    assert(usbd_image_commit(&image) == ESP_OK && exists(path));
    assert(usbd_image_close(&image) == ESP_OK && usbd_test_allocations == 0);

    /* Existing capacity is persisted, independent of the new-image setting. */
    assert(usbd_image_open(&image, path, 8U * mib, 64U * mib, &created) == ESP_OK && !created);
    assert(image.bytes == bytes && usbd_image_validate_fat(&image) == ESP_OK);
    assert(usbd_image_read(&image, boundary, received, sizeof(received)) == ESP_OK);
    assert(!memcmp(sent, received, sizeof(sent)));
    assert(usbd_image_write(&image, 1024, sent, sizeof(sent)) == ESP_OK);
    fail_write = true;
    assert(usbd_image_sync(&image) == ESP_FAIL && image.dirty);
    fail_write = false;
    assert(usbd_image_sync(&image) == ESP_OK && !image.dirty);
    assert(usbd_image_close(&image) == ESP_OK && usbd_test_allocations == 0);
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_OK);
    assert(usbd_image_read(&image, 1024, received, sizeof(received)) == ESP_OK);
    assert(!memcmp(sent, received, sizeof(sent)));
    test_overlay(&image);
    test_log_recovery(&image);
    uint8_t invalid = 0;
    assert(usbd_image_write(&image, 510, &invalid, 1) == ESP_OK);
    assert(usbd_image_sync(&image) == ESP_OK);
    assert(usbd_image_validate_fat(&image) == ESP_ERR_INVALID_RESPONSE);
    seed_boot(&image);
    test_mbr(&image);
    assert(usbd_image_close(&image) == ESP_OK);

    /* Invalid manifests fail on open; damaged shards fail before access. */
    name(other, sizeof(other), path, "manifest.bin");
    int manifest = open(other, O_RDWR);
    assert(manifest >= 0 && pwrite(manifest, "x", 1, 8) == 1);
    assert(usbd_image_open(&image, path, bytes, USBD_IMAGE_SPACE_UNKNOWN, &created) == ESP_ERR_INVALID_RESPONSE);
    uint8_t bad;
    assert(pread(manifest, &bad, 1, 8) == 1 && bad == 'x');
    bad = 2;
    assert(pwrite(manifest, &bad, 1, 8) == 1 && close(manifest) == 0);
    name(other, sizeof(other), path, "000/01.bin");
    assert(truncate(other, USBD_IMAGE_CHUNK_BYTES - 1) == 0);
    assert(usbd_image_open(&image, path, bytes, USBD_IMAGE_SPACE_UNKNOWN, &created) == ESP_OK && !created);
    assert(usbd_image_read(&image, USBD_IMAGE_CHUNK_BYTES, &bad, 1) == ESP_ERR_INVALID_SIZE);
    assert(usbd_image_write(&image, USBD_IMAGE_CHUNK_BYTES, &bad, 1) == ESP_ERR_INVALID_SIZE);
    assert(usbd_image_close(&image) == ESP_OK);
    struct stat st;
    assert(stat(other, &st) == 0 && st.st_size == USBD_IMAGE_CHUNK_BYTES - 1);
    assert(unlink(other) == 0);
    assert(usbd_image_open(&image, path, bytes, USBD_IMAGE_SPACE_UNKNOWN, &created) == ESP_OK && !created);
    assert(usbd_image_read(&image, USBD_IMAGE_CHUNK_BYTES, &bad, 1) != ESP_OK);
    assert(usbd_image_close(&image) == ESP_OK && !exists(other));

    /* Preflight and allocation failures must not create staging directories. */
    name(path, sizeof(path), argv[1], "no-space");
    assert(usbd_image_open(&image, path, bytes, USBD_IMAGE_SPACE_UNKNOWN, &created) == ESP_ERR_NOT_FOUND);
    assert(!exists(path));
    assert(usbd_image_open(&image, path, bytes, bytes, &created) == ESP_ERR_NO_MEM);
    assert(!exists(path));
    snprintf(other, sizeof(other), "%s.init", path);
    assert(!exists(other));
    usbd_test_fail_allocation = 1;
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_ERR_NO_MEM);
    usbd_test_fail_allocation = 0;
    assert(!exists(other));

    /* Interrupted initialization is preserved and never silently resumed. */
    name(path, sizeof(path), argv[1], "interrupted");
    fail_write = true;
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_FAIL);
    fail_write = false;
    snprintf(other, sizeof(other), "%s.init/000/00.bin", path);
    assert(stat(other, &st) == 0 && st.st_size == 0 && usbd_test_allocations == 0);
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_ERR_INVALID_STATE);
    assert(stat(other, &st) == 0 && st.st_size == 0);
    name(path, sizeof(path), argv[1], "foreign");
    assert(mkdir(path, 0700) == 0);
    assert(usbd_image_open(&image, path, bytes, 64U * mib, &created) == ESP_ERR_INVALID_RESPONSE);
    assert(exists(path));

    char retained[8];
    assert(pread(user, retained, sizeof(retained), 0) == sizeof(retained));
    assert(!memcmp(retained, "retained", sizeof(retained)) && close(user) == 0);
    test_manifest_upgrade(argv[1]);
    assert(usbd_test_allocations == 0);
    puts("PORT storage image: persistence, boundaries and failure preservation passed");
    return 0;
}
