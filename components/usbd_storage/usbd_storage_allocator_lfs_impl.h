// SPDX-License-Identifier: Apache-2.0
// Appended only to the exact-pinned LittleFS translation unit by local CMake.
#include "usbd_storage_allocator.h"
#include "psa/crypto.h"

static bool usbd_allocator_clean(lfs_t *fs)
{
    return fs && fs->cfg && fs->lookahead.buffer && !fs->mlist && fs->pcache.block == LFS_BLOCK_NULL &&
           lfs_gstate_iszero(&fs->gstate) && lfs_gstate_iszero(&fs->gdisk) && lfs_gstate_iszero(&fs->gdelta);
}

static uint32_t usbd_allocator_free(const uint8_t *bitmap, uint32_t next, uint32_t size)
{
    uint32_t count = 0;
    for (uint32_t i = next; i < size; ++i) if (!(bitmap[i / 8U] & (1U << (i % 8U)))) ++count;
    return count;
}

static bool usbd_allocator_window(lfs_t *fs, uint32_t start, uint32_t size,
                                   uint32_t next, uint32_t ckpoint)
{
    return fs->block_count && start < fs->block_count && next < size && size <= fs->block_count &&
           size <= 8U * fs->cfg->lookahead_size && ckpoint <= fs->block_count && ckpoint >= size - next;
}

static void usbd_allocator_geometry(lfs_t *fs, uint8_t *blob)
{
    usbd_allocator_put32(blob + 20, LFS_DISK_VERSION);
    usbd_allocator_put32(blob + 24, fs->cfg->block_size);
    usbd_allocator_put32(blob + 28, fs->block_count);
    usbd_allocator_put32(blob + 32, fs->cfg->read_size);
    usbd_allocator_put32(blob + 36, fs->cfg->prog_size);
    usbd_allocator_put32(blob + 40, fs->cfg->cache_size);
    usbd_allocator_put32(blob + 44, fs->cfg->lookahead_size);
    usbd_allocator_put32(blob + 48, fs->name_max);
    usbd_allocator_put32(blob + 52, fs->file_max);
    usbd_allocator_put32(blob + 56, fs->attr_max);
    usbd_allocator_put32(blob + 112, lfs_min(fs->root[0], fs->root[1]));
    usbd_allocator_put32(blob + 116, lfs_max(fs->root[0], fs->root[1]));
}

static int usbd_allocator_fingerprint(lfs_t *fs, const uint8_t *geometry, uint8_t digest[32])
{
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;
    uint8_t *block = lfs_malloc(fs->cfg->block_size);
    if (!block) return LFS_ERR_NOMEM;
    int err = LFS_ERR_IO;
    size_t digest_bytes = 0;
    static const uint8_t domain[] = "PORT-LA-FINGERPRINT-1";
    if (psa_crypto_init() != PSA_SUCCESS || psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS ||
        psa_hash_update(&hash, domain, sizeof(domain)) != PSA_SUCCESS ||
        psa_hash_update(&hash, geometry + 20, 40) != PSA_SUCCESS ||
        psa_hash_update(&hash, geometry + 112, 8) != PSA_SUCCESS) goto done;
    lfs_mdir_t dir = {.tail = {0, 1}};
    struct lfs_tortoise_t tortoise = {.pair = {LFS_BLOCK_NULL, LFS_BLOCK_NULL}, .i = 1, .period = 1};
    uint32_t pairs = 0;
    while (!lfs_pair_isnull(dir.tail)) {
        if (++pairs > fs->block_count / 2U || dir.tail[0] >= fs->block_count ||
            dir.tail[1] >= fs->block_count || dir.tail[0] == dir.tail[1]) {
            err = LFS_ERR_CORRUPT;
            goto done;
        }
        err = lfs_tortoise_detectcycles(&dir, &tortoise);
        if (err) goto done;
        lfs_block_t pair[2] = {lfs_min(dir.tail[0], dir.tail[1]), lfs_max(dir.tail[0], dir.tail[1])};
        err = lfs_dir_fetch(fs, &dir, dir.tail);
        if (err) goto done;
        for (unsigned i = 0; i < 2; ++i) {
            uint8_t address[4];
            usbd_allocator_put32(address, pair[i]);
            /* Hash both complete logical metadata blocks, including inactive
             * contents. No file CTZ chains are followed or modified. */
            err = fs->cfg->read(fs->cfg, pair[i], 0, block, fs->cfg->block_size);
            if (err) goto done;
            if (psa_hash_update(&hash, address, sizeof(address)) != PSA_SUCCESS ||
                psa_hash_update(&hash, block, fs->cfg->block_size) != PSA_SUCCESS) {
                err = LFS_ERR_IO;
                goto done;
            }
        }
    }
    err = psa_hash_finish(&hash, digest, 32, &digest_bytes) == PSA_SUCCESS && digest_bytes == 32 ? 0 : LFS_ERR_IO;
done:
    (void)psa_hash_abort(&hash);
    lfs_free(block);
    return err;
}

int usbd_lfs_allocator_export(lfs_t *fs, void *data, size_t capacity, size_t *bytes)
{
    if (!bytes) return LFS_ERR_INVAL;
    *bytes = 0;
    if (!usbd_allocator_clean(fs)) return LFS_ERR_BADF;
    if (!fs->cfg->lookahead_size || fs->cfg->lookahead_size > USBD_ALLOCATOR_LOOKAHEAD_MAX ||
        !usbd_allocator_window(fs, fs->lookahead.start, fs->lookahead.size,
                                fs->lookahead.next, fs->lookahead.ckpoint)) return LFS_ERR_NOSPC;
    uint32_t remaining = usbd_allocator_free(fs->lookahead.buffer, fs->lookahead.next, fs->lookahead.size);
    if (remaining < USBD_ALLOCATOR_MIN_FREE) return LFS_ERR_NOSPC;
    size_t needed = USBD_ALLOCATOR_HEADER_BYTES + fs->cfg->lookahead_size;
    *bytes = needed;
    if (!data && !capacity) return 0;
    if (!data || capacity < needed) return LFS_ERR_INVAL;
    uint8_t *blob = data;
    memset(blob, 0, needed);
    memcpy(blob, "PORTLA01", 8);
    usbd_allocator_put32(blob + 8, 1);
    usbd_allocator_put32(blob + 12, USBD_ALLOCATOR_HEADER_BYTES);
    usbd_allocator_put32(blob + 16, (uint32_t)needed);
    usbd_allocator_geometry(fs, blob);
    usbd_allocator_put32(blob + 60, fs->lookahead.start);
    usbd_allocator_put32(blob + 64, fs->lookahead.size);
    usbd_allocator_put32(blob + 68, fs->lookahead.next);
    usbd_allocator_put32(blob + 72, fs->lookahead.ckpoint);
    usbd_allocator_put32(blob + 76, remaining);
    int err = usbd_allocator_fingerprint(fs, blob, blob + USBD_ALLOCATOR_HASH_OFFSET);
    if (err) return err;
    memcpy(blob + USBD_ALLOCATOR_HEADER_BYTES, fs->lookahead.buffer, fs->cfg->lookahead_size);
    usbd_allocator_put32(blob + USBD_ALLOCATOR_CRC_OFFSET, usbd_allocator_crc(blob, needed));
    return 0;
}

int usbd_lfs_allocator_import(lfs_t *fs, const void *data, size_t bytes)
{
    if (!usbd_allocator_clean(fs)) return LFS_ERR_BADF;
    if (!usbd_allocator_blob_valid(data, bytes)) return LFS_ERR_INVAL;
    const uint8_t *blob = data;
    uint8_t geometry[USBD_ALLOCATOR_HEADER_BYTES] = {0};
    usbd_allocator_geometry(fs, geometry);
    if (memcmp(blob + 20, geometry + 20, 40) || memcmp(blob + 112, geometry + 112, 8) ||
        bytes != USBD_ALLOCATOR_HEADER_BYTES + fs->cfg->lookahead_size || usbd_allocator_get32(blob + 120)) {
        return LFS_ERR_INVAL;
    }
    uint32_t start = usbd_allocator_get32(blob + 60), size = usbd_allocator_get32(blob + 64);
    uint32_t next = usbd_allocator_get32(blob + 68), ckpoint = usbd_allocator_get32(blob + 72);
    if (!usbd_allocator_window(fs, start, size, next, ckpoint)) return LFS_ERR_INVAL;
    uint32_t remaining = usbd_allocator_free(blob + USBD_ALLOCATOR_HEADER_BYTES, next, size);
    if (remaining < USBD_ALLOCATOR_MIN_FREE || remaining != usbd_allocator_get32(blob + 76)) return LFS_ERR_NOSPC;
    uint8_t digest[32];
    int err = usbd_allocator_fingerprint(fs, geometry, digest);
    if (err) return err;
    if (memcmp(digest, blob + USBD_ALLOCATOR_HASH_OFFSET, sizeof(digest))) return LFS_ERR_CORRUPT;
    /* Never reset next: consumed zero bits may now contain live file blocks. */
    memcpy(fs->lookahead.buffer, blob + USBD_ALLOCATOR_HEADER_BYTES, fs->cfg->lookahead_size);
    fs->lookahead.start = start;
    fs->lookahead.size = size;
    fs->lookahead.next = next;
    fs->lookahead.ckpoint = ckpoint;
    return 0;
}
