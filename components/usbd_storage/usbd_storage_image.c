// SPDX-License-Identifier: Apache-2.0
#include "usbd_storage_image.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define SHARDS_PER_DIRECTORY 16U
#define MANIFEST_BYTES 32U
#define MIN_IMAGE_BYTES (4ULL * 1024U * 1024U)
#define MIN_RESERVE_BYTES (8ULL * 1024U * 1024U)
#define FILE_PATH_BYTES (USBD_IMAGE_PATH_BYTES + 32U)

static const uint8_t MANIFEST_MAGIC[8] = {'P', 'O', 'R', 'T', 'U', 'D', 'K', '1'};
static const uint8_t LOG_MAGIC[8] = {'P', 'O', 'R', 'T', 'O', 'V', 'L', '1'};

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)p[1] << 8;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

static const uint32_t CRC32_NIBBLE[16] = {
    0x00000000U, 0x1db71064U, 0x3b6e20c8U, 0x26d930acU,
    0x76dc4190U, 0x6b6b51f4U, 0x4db26158U, 0x5005713cU,
    0xedb88320U, 0xf00f9344U, 0xd6d6a3e8U, 0xcb61b38cU,
    0x9b64c2b0U, 0x86d3d2d4U, 0xa00ae278U, 0xbdbdf21cU,
};

static uint32_t crc_update(uint32_t crc, const uint8_t *data, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        crc = (crc >> 4) ^ CRC32_NIBBLE[crc & 0x0fU];
        crc = (crc >> 4) ^ CRC32_NIBBLE[crc & 0x0fU];
    }
    return crc;
}

static uint32_t checksum(const uint8_t *data, size_t length)
{
    return ~crc_update(UINT32_MAX, data, length);
}

static uint32_t record_checksum(const uint8_t *record)
{
    uint32_t crc = crc_update(UINT32_MAX, record, 12);
    return ~crc_update(crc, record + USBD_IMAGE_SECTOR_BYTES, USBD_IMAGE_SECTOR_BYTES);
}

static bool valid_capacity(uint64_t bytes)
{
    return bytes >= MIN_IMAGE_BYTES && bytes <= USBD_IMAGE_MAX_BYTES &&
           bytes % USBD_IMAGE_CHUNK_BYTES == 0;
}

static uint64_t reserve_bytes(uint64_t bytes)
{
    return bytes / 4U > MIN_RESERVE_BYTES ? bytes / 4U : MIN_RESERVE_BYTES;
}

/* Return NOT_FOUND only for a missing path, never for another stat failure. */
static esp_err_t path_stat(const char *path, struct stat *st)
{
#ifdef ESP_PLATFORM
    /* LittleFS has no symlinks; ESP-IDF VFS provides stat, not lstat. */
    if (stat(path, st) == 0) {
#else
    if (lstat(path, st) == 0) {
#endif
        return ESP_OK;
    }
    return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
}

static esp_err_t read_exact(int fd, void *buffer, size_t length, off_t offset)
{
    uint8_t *out = buffer;
    while (length) {
        ssize_t n = pread(fd, out, length, offset);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return ESP_FAIL;
        }
        out += n;
        offset += n;
        length -= (size_t)n;
    }
    return ESP_OK;
}

static esp_err_t write_exact(int fd, const void *buffer, size_t length, off_t offset)
{
    const uint8_t *in = buffer;
    while (length) {
        ssize_t n = pwrite(fd, in, length, offset);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return ESP_FAIL;
        }
        in += n;
        offset += n;
        length -= (size_t)n;
    }
    return ESP_OK;
}

static esp_err_t append_exact(int fd, const void *buffer, size_t length)
{
    const uint8_t *in = buffer;
    while (length) {
        ssize_t n = write(fd, in, length);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return ESP_FAIL;
        in += n;
        length -= (size_t)n;
    }
    return ESP_OK;
}

static void make_manifest(const usbd_image_t *image, uint32_t version, uint8_t *manifest)
{
    memset(manifest, 0, MANIFEST_BYTES);
    memcpy(manifest, MANIFEST_MAGIC, sizeof(MANIFEST_MAGIC));
    put32(manifest + 8, version);
    put32(manifest + 12, USBD_IMAGE_SECTOR_BYTES);
    put32(manifest + 16, USBD_IMAGE_CHUNK_BYTES);
    put32(manifest + 20, (uint32_t)image->bytes);
    put32(manifest + 24, (uint32_t)(image->bytes >> 32));
    put32(manifest + 28, checksum(manifest, 28));
}

static esp_err_t ensure_manifest_v2(usbd_image_t *image)
{
    if (image->creating || image->manifest_version == 2) return ESP_OK;
    uint8_t manifest[MANIFEST_BYTES];
    make_manifest(image, 2, manifest);
    char pending[FILE_PATH_BYTES], final[FILE_PATH_BYTES];
    snprintf(pending, sizeof(pending), "%s/manifest.upgrade", image->path);
    snprintf(final, sizeof(final), "%s/manifest.bin", image->path);
    int fd = open(pending, O_RDWR | O_CREAT | O_EXCL, 0664);
    bool owned = fd >= 0;
    if (fd < 0 && errno == EEXIST) {
        struct stat st;
        if (path_stat(pending, &st) != ESP_OK || !S_ISREG(st.st_mode) ||
            st.st_size < 0 || st.st_size > MANIFEST_BYTES) return ESP_ERR_INVALID_RESPONSE;
        fd = open(pending, O_RDWR);
        if (fd < 0) return ESP_FAIL;
        uint8_t previous[MANIFEST_BYTES];
        esp_err_t err = read_exact(fd, previous, (size_t)st.st_size, 0);
        if (err != ESP_OK || memcmp(previous, manifest, (size_t)st.st_size)) {
            close(fd);
            return ESP_ERR_INVALID_RESPONSE;
        }
        /* A matching incomplete upgrade is ours, never an arbitrary file. */
        owned = true;
    }
    if (fd < 0) return ESP_FAIL;
    esp_err_t err = write_exact(fd, manifest, sizeof(manifest), 0);
    if (err == ESP_OK && fsync(fd) != 0) err = ESP_FAIL;
    if (close(fd) != 0 && err == ESP_OK) err = ESP_FAIL;
    if (err != ESP_OK) {
        if (owned) (void)unlink(pending);
        return err;
    }
    /* LittleFS rename commits the complete new manifest atomically. Older
     * firmware rejects v2 instead of silently ignoring authoritative logs. */
    if (rename(pending, final) != 0) return ESP_FAIL;
    image->manifest_version = 2;
    return ESP_OK;
}

static void shard_path(const usbd_image_t *image, uint32_t chunk, char *path)
{
    snprintf(path, FILE_PATH_BYTES, "%s/%03lu/%02lu.bin", image->path,
             (unsigned long)(chunk / SHARDS_PER_DIRECTORY),
             (unsigned long)(chunk % SHARDS_PER_DIRECTORY));
}

static void log_path(const usbd_image_t *image, uint32_t chunk, char *path)
{
    snprintf(path, FILE_PATH_BYTES, "%s/%03lu/%02lu.log", image->path,
             (unsigned long)(chunk / SHARDS_PER_DIRECTORY),
             (unsigned long)(chunk % SHARDS_PER_DIRECTORY));
}

static void tmp_path(const usbd_image_t *image, uint32_t chunk, char *path)
{
    snprintf(path, FILE_PATH_BYTES, "%s/%03lu/%02lu.tmp", image->path,
             (unsigned long)(chunk / SHARDS_PER_DIRECTORY),
             (unsigned long)(chunk % SHARDS_PER_DIRECTORY));
}

static void bak_path(const usbd_image_t *image, uint32_t chunk, char *path)
{
    snprintf(path, FILE_PATH_BYTES, "%s/%03lu/%02lu.bak", image->path,
             (unsigned long)(chunk / SHARDS_PER_DIRECTORY),
             (unsigned long)(chunk % SHARDS_PER_DIRECTORY));
}

static esp_err_t close_fd_checked(int *fd, bool *writable)
{
    if (*fd < 0) return ESP_OK;
    if (close(*fd) != 0) return ESP_FAIL;
    *fd = -1;
    if (writable) *writable = false;
    return ESP_OK;
}

static esp_err_t recover_chunk_staging(const usbd_image_t *image, uint32_t chunk)
{
    char tmp[FILE_PATH_BYTES], bak[FILE_PATH_BYTES], bin[FILE_PATH_BYTES];
    tmp_path(image, chunk, tmp);
    bak_path(image, chunk, bak);
    shard_path(image, chunk, bin);
    struct stat st_tmp, st_bak;
    esp_err_t has_tmp = path_stat(tmp, &st_tmp);
    if (has_tmp != ESP_OK && has_tmp != ESP_ERR_NOT_FOUND) return has_tmp;
    esp_err_t has_bak = path_stat(bak, &st_bak);
    if (has_bak != ESP_OK && has_bak != ESP_ERR_NOT_FOUND) return has_bak;
    if (has_tmp == ESP_OK && has_bak == ESP_OK) {
        if (!S_ISREG(st_tmp.st_mode) || st_tmp.st_size != USBD_IMAGE_CHUNK_BYTES ||
            !S_ISREG(st_bak.st_mode)) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        /* .log was moved aside to .bak after .tmp became durable: finish commit. */
        if (rename(tmp, bin) != 0) return ESP_FAIL;
        if (unlink(bak) != 0) return ESP_FAIL;
    } else if (has_bak == ESP_OK) {
        if (!S_ISREG(st_bak.st_mode)) return ESP_ERR_INVALID_RESPONSE;
        /* .tmp already replaced .bin atomically: retire the superseded log. */
        if (unlink(bak) != 0) return ESP_FAIL;
    } else if (has_tmp == ESP_OK) {
        if (!S_ISREG(st_tmp.st_mode)) return ESP_ERR_INVALID_RESPONSE;
        /* Crashed before .log was moved aside: discard uncommitted .tmp. */
        if (unlink(tmp) != 0) return ESP_FAIL;
    }
    return ESP_OK;
}

static bool valid_record_header(const uint8_t *record, size_t length)
{
    size_t magic = length < sizeof(LOG_MAGIC) ? length : sizeof(LOG_MAGIC);
    if (memcmp(record, LOG_MAGIC, magic)) return false;
    if (length >= 12 && get32(record + 8) >= USBD_IMAGE_CHUNK_BYTES / USBD_IMAGE_SECTOR_BYTES) {
        return false;
    }
    size_t end = length < USBD_IMAGE_SECTOR_BYTES ? length : USBD_IMAGE_SECTOR_BYTES;
    for (size_t i = 16; i < end; ++i) {
        if (record[i]) return false;
    }
    return true;
}

static esp_err_t ensure_loaded(usbd_image_t *image)
{
    if (image->loaded) return ESP_OK;
    esp_err_t err = read_exact(image->fd, image->buffer, USBD_IMAGE_CHUNK_BYTES, 0);
    if (err != ESP_OK) return err;
    if (image->log_present) {
        uint8_t record[USBD_IMAGE_LOG_RECORD_BYTES];
        for (uint32_t i = 0; i < image->log_records; ++i) {
            err = read_exact(image->log_fd, record, sizeof(record), (off_t)i * sizeof(record));
            if (err != ESP_OK) return err;
            if (!valid_record_header(record, sizeof(record)) ||
                get32(record + 12) != record_checksum(record)) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            memcpy(image->buffer + get32(record + 8) * USBD_IMAGE_SECTOR_BYTES,
                   record + USBD_IMAGE_SECTOR_BYTES, USBD_IMAGE_SECTOR_BYTES);
        }
        if (image->log_tail) {
            struct stat st;
            if (fstat(image->log_fd, &st) != 0) return ESP_FAIL;
            size_t tail = (size_t)st.st_size % USBD_IMAGE_LOG_RECORD_BYTES;
            err = read_exact(image->log_fd, record, tail,
                              (off_t)image->log_records * USBD_IMAGE_LOG_RECORD_BYTES);
            if (err != ESP_OK) return err;
            /* Only an incomplete final append is recoverable. Complete bad
             * records, including the last one, are never silently discarded. */
            if (!valid_record_header(record, tail)) return ESP_ERR_INVALID_RESPONSE;
        }
    }
    image->loaded = true;
    return ESP_OK;
}

static void clear_dirty(usbd_image_t *image)
{
    image->dirty = false;
    image->dirty_sectors[0] = image->dirty_sectors[1] = 0;
}

static esp_err_t compact_chunk(usbd_image_t *image)
{
    /* Stage the merged shard in .tmp and commit with atomic rename so an
     * interruption never mixes unacknowledged sectors in .bin with an old .log. */
    char bin[FILE_PATH_BYTES], log[FILE_PATH_BYTES], tmp[FILE_PATH_BYTES], bak[FILE_PATH_BYTES];
    shard_path(image, image->chunk, bin);
    log_path(image, image->chunk, log);
    tmp_path(image, image->chunk, tmp);
    bak_path(image, image->chunk, bak);
    struct stat st;
    esp_err_t has_bak = path_stat(bak, &st);
    if (has_bak != ESP_OK && has_bak != ESP_ERR_NOT_FOUND) return has_bak;

    image->modified = true;
    if (has_bak == ESP_ERR_NOT_FOUND) {
        int tfd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0664);
        if (tfd < 0) return ESP_FAIL;
        esp_err_t err = write_exact(tfd, image->buffer, USBD_IMAGE_CHUNK_BYTES, 0);
        if (err == ESP_OK && fsync(tfd) != 0) err = ESP_FAIL;
        if (close(tfd) != 0 && err == ESP_OK) err = ESP_FAIL;
        if (err != ESP_OK) {
            (void)unlink(tmp);
            return err;
        }
        /* Keep FDs intact on close failure so LittleFS never leaks cache slots. */
        if (close_fd_checked(&image->log_fd, &image->log_writable) != ESP_OK) {
            (void)unlink(tmp);
            return ESP_FAIL;
        }
        if (close_fd_checked(&image->fd, &image->fd_writable) != ESP_OK) {
            (void)unlink(tmp);
            return ESP_FAIL;
        }
        if (image->log_present) {
            if (rename(log, bak) != 0) {
                (void)unlink(tmp);
                return ESP_FAIL;
            }
            has_bak = ESP_OK;
        }
    }
    esp_err_t has_tmp = path_stat(tmp, &st);
    if (has_tmp == ESP_OK) {
        if (rename(tmp, bin) != 0) return ESP_FAIL;
    } else if (has_tmp != ESP_ERR_NOT_FOUND) {
        return has_tmp;
    }
    if (has_bak == ESP_OK && unlink(bak) != 0) {
        return ESP_FAIL;
    }
    int flags = image->creating ? O_RDWR : O_RDONLY;
    image->fd = open(bin, flags);
    if (image->fd < 0) return ESP_FAIL;
    image->fd_writable = image->creating;
    image->log_present = image->log_tail = false;
    image->log_records = 0;
    clear_dirty(image);
    return ESP_OK;
}

static esp_err_t flush_chunk(usbd_image_t *image)
{
    if (!image->dirty) return ESP_OK;
    esp_err_t upgraded = ensure_manifest_v2(image);
    if (upgraded != ESP_OK) return upgraded;
    unsigned count = 0;
    for (unsigned sector = 0; sector < 128; ++sector) {
        if (image->dirty_sectors[sector / 64U] & (1ULL << (sector % 64U))) ++count;
    }
    /* The bounded 128-KiB log can hold one complete shard rewrite. A later
     * overflow compacts only this shard, never migrates/reformats the volume. */
    if (image->log_records + count > USBD_IMAGE_LOG_RECORDS) return compact_chunk(image);
    bool created_log = false;
    char path[FILE_PATH_BYTES];
    log_path(image, image->chunk, path);
    if (image->log_fd >= 0 && !image->log_writable) {
        if (close_fd_checked(&image->log_fd, &image->log_writable) != ESP_OK) return ESP_FAIL;
    }
    if (image->log_fd < 0) {
        image->log_fd = open(path, image->log_present ? O_RDWR : O_RDWR | O_CREAT | O_EXCL, 0664);
        if (image->log_fd < 0) return ESP_FAIL;
        created_log = !image->log_present;
        image->log_present = true;
        image->log_writable = true;
    }
    image->modified = true;
    if (image->log_tail) {
        /* This tail was not acknowledged: preserve every complete valid record
         * and replace only the incomplete/failed append before retrying. */
        if (ftruncate(image->log_fd, (off_t)image->log_records * USBD_IMAGE_LOG_RECORD_BYTES) != 0) {
            return ESP_FAIL;
        }
        image->log_tail = false;
    }
    off_t end = (off_t)image->log_records * USBD_IMAGE_LOG_RECORD_BYTES;
    if (lseek(image->log_fd, end, SEEK_SET) != end) return ESP_FAIL;
    uint8_t record[USBD_IMAGE_LOG_RECORD_BYTES];
    uint32_t appended = image->log_records;
    for (unsigned sector = 0; sector < 128; ++sector) {
        if (!(image->dirty_sectors[sector / 64U] & (1ULL << (sector % 64U)))) continue;
        memset(record, 0, USBD_IMAGE_SECTOR_BYTES);
        memcpy(record, LOG_MAGIC, sizeof(LOG_MAGIC));
        put32(record + 8, sector);
        memcpy(record + USBD_IMAGE_SECTOR_BYTES,
               image->buffer + sector * USBD_IMAGE_SECTOR_BYTES, USBD_IMAGE_SECTOR_BYTES);
        put32(record + 12, record_checksum(record));
        /* Keep the append position: VFS pwrite restores the old seek position
         * and would force LittleFS to flush/COW each partial page separately. */
        esp_err_t err = append_exact(image->log_fd, record, sizeof(record));
        if (err != ESP_OK) {
            image->log_tail = true;
            if (created_log && image->log_records == 0 &&
                close_fd_checked(&image->log_fd, &image->log_writable) == ESP_OK &&
                unlink(path) == 0) {
                image->log_present = image->log_tail = false;
            }
            return err;
        }
        ++appended;
    }
    if (fsync(image->log_fd) != 0) {
        image->log_tail = true;
        return ESP_FAIL;
    }
    image->log_records = appended;
    clear_dirty(image);
    return ESP_OK;
}

static esp_err_t close_chunk(usbd_image_t *image)
{
    esp_err_t err = ESP_OK;
    if (close_fd_checked(&image->log_fd, &image->log_writable) != ESP_OK) {
        err = ESP_FAIL;
    }
    if (close_fd_checked(&image->fd, &image->fd_writable) != ESP_OK) {
        err = ESP_FAIL;
    }
    if (err == ESP_OK) {
        image->loaded = image->log_present = image->log_tail = false;
        image->log_records = 0;
        image->chunk = UINT32_MAX;
    }
    return err;
}

static esp_err_t select_chunk(usbd_image_t *image, uint32_t chunk)
{
    if ((image->fd >= 0 || image->loaded) && image->chunk == chunk) {
        return ESP_OK;
    }
    esp_err_t err = flush_chunk(image);
    if (err != ESP_OK) {
        return err;
    }
    err = close_chunk(image);
    if (err != ESP_OK) return err;
    err = recover_chunk_staging(image, chunk);
    if (err != ESP_OK) return err;
    char path[FILE_PATH_BYTES];
    shard_path(image, chunk, path);
    int flags = image->creating ? O_RDWR : O_RDONLY;
    image->fd = open(path, flags);
    if (image->fd < 0) {
        return ESP_FAIL;
    }
    image->fd_writable = image->creating;
    struct stat st;
    if (fstat(image->fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != USBD_IMAGE_CHUNK_BYTES) {
        (void)close_fd_checked(&image->fd, &image->fd_writable);
        return ESP_ERR_INVALID_SIZE;
    }
    image->chunk = chunk;
    log_path(image, chunk, path);
    err = path_stat(path, &st);
    if (err == ESP_OK) {
        if (!image->creating && image->manifest_version < 2) {
            (void)close_chunk(image);
            return ESP_ERR_INVALID_RESPONSE;
        }
        if (!S_ISREG(st.st_mode) || st.st_size < 0 ||
            (uint64_t)st.st_size > USBD_IMAGE_LOG_RECORDS * USBD_IMAGE_LOG_RECORD_BYTES) {
            (void)close_chunk(image);
            return ESP_ERR_INVALID_RESPONSE;
        }
        image->log_fd = open(path, O_RDONLY);
        if (image->log_fd < 0) {
            (void)close_chunk(image);
            return ESP_FAIL;
        }
        image->log_present = true;
        image->log_writable = false;
        image->log_records = (uint32_t)(st.st_size / USBD_IMAGE_LOG_RECORD_BYTES);
        image->log_tail = st.st_size % USBD_IMAGE_LOG_RECORD_BYTES != 0;
    } else if (err != ESP_ERR_NOT_FOUND) {
        (void)close_chunk(image);
        return err;
    }
    return ESP_OK;
}

static esp_err_t manifest_read(usbd_image_t *image)
{
    char path[FILE_PATH_BYTES];
    snprintf(path, sizeof(path), "%s/manifest.bin", image->path);
    struct stat st;
    if (path_stat(path, &st) != ESP_OK || !S_ISREG(st.st_mode) || st.st_size != MANIFEST_BYTES) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return ESP_FAIL;
    }
    uint8_t manifest[MANIFEST_BYTES];
    esp_err_t err = read_exact(fd, manifest, sizeof(manifest), 0);
    if (close(fd) != 0 && err == ESP_OK) {
        err = ESP_FAIL;
    }
    if (err != ESP_OK) {
        return err;
    }
    uint64_t bytes = (uint64_t)get32(manifest + 20) | (uint64_t)get32(manifest + 24) << 32;
    uint32_t version = get32(manifest + 8);
    if (memcmp(manifest, MANIFEST_MAGIC, sizeof(MANIFEST_MAGIC)) || (version != 1 && version != 2) ||
        get32(manifest + 12) != USBD_IMAGE_SECTOR_BYTES || get32(manifest + 16) != USBD_IMAGE_CHUNK_BYTES ||
        get32(manifest + 28) != checksum(manifest, 28) || !valid_capacity(bytes)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    image->bytes = bytes;
    image->manifest_version = version;
    return ESP_OK;
}

static esp_err_t ensure_parent(const char *path)
{
    char parent[USBD_IMAGE_PATH_BYTES];
    snprintf(parent, sizeof(parent), "%s", path);
    char *slash = strrchr(parent, '/');
    if (!slash || slash == parent) {
        return ESP_ERR_INVALID_ARG;
    }
    *slash = 0;
    struct stat st;
    esp_err_t err = path_stat(parent, &st);
    if (err == ESP_ERR_NOT_FOUND) {
        return mkdir(parent, 0775) == 0 ? ESP_OK : ESP_FAIL;
    }
    return err == ESP_OK && S_ISDIR(st.st_mode) ? ESP_OK : ESP_FAIL;
}

static esp_err_t allocate_shards(usbd_image_t *image)
{
    memset(image->buffer, 0, USBD_IMAGE_CHUNK_BYTES);
    uint32_t chunks = (uint32_t)(image->bytes / USBD_IMAGE_CHUNK_BYTES);
    for (uint32_t chunk = 0; chunk < chunks; ++chunk) {
        char path[FILE_PATH_BYTES];
        if (chunk % SHARDS_PER_DIRECTORY == 0) {
            snprintf(path, sizeof(path), "%s/%03lu", image->path,
                     (unsigned long)(chunk / SHARDS_PER_DIRECTORY));
            if (mkdir(path, 0775) != 0) {
                return ESP_FAIL;
            }
        }
        shard_path(image, chunk, path);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0664);
        if (fd < 0) {
            return ESP_FAIL;
        }
        esp_err_t err = write_exact(fd, image->buffer, USBD_IMAGE_CHUNK_BYTES, 0);
        if (err == ESP_OK && fsync(fd) != 0) {
            err = ESP_FAIL;
        }
        if (close(fd) != 0 && err == ESP_OK) {
            err = ESP_FAIL;
        }
        if (err != ESP_OK) {
            return err;
        }
#ifdef ESP_PLATFORM
        vTaskDelay(1);
#endif
    }
    return ESP_OK;
}

esp_err_t usbd_image_open(usbd_image_t *image, const char *path, uint64_t new_bytes,
                          uint64_t available_bytes, bool *created)
{
    if (!image || !path || !created || strlen(path) + sizeof(".init") > USBD_IMAGE_PATH_BYTES ||
        !valid_capacity(new_bytes)) {
        return ESP_ERR_INVALID_ARG;
    }
    *created = false;
    memset(image, 0, sizeof(*image));
    image->fd = -1;
    image->log_fd = -1;
    image->chunk = UINT32_MAX;
    snprintf(image->final_path, sizeof(image->final_path), "%s", path);
    snprintf(image->path, sizeof(image->path), "%s.init", path);
    struct stat st;
    esp_err_t err = path_stat(image->path, &st);
    /* An interrupted or foreign staging directory is never resumed or removed. */
    if (err != ESP_ERR_NOT_FOUND) {
        return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
    }
    err = path_stat(path, &st);
    if (err == ESP_OK) {
        if (!S_ISDIR(st.st_mode)) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        snprintf(image->path, sizeof(image->path), "%s", path);
        err = manifest_read(image);
        if (err != ESP_OK) {
            return err;
        }
        if (available_bytes != USBD_IMAGE_SPACE_UNKNOWN && available_bytes < reserve_bytes(image->bytes)) {
            return ESP_ERR_NO_MEM;
        }
    } else if (err == ESP_ERR_NOT_FOUND) {
        if (available_bytes == USBD_IMAGE_SPACE_UNKNOWN) return ESP_ERR_NOT_FOUND;
        image->bytes = new_bytes;
        /* CTZ pointers and directory metadata cost additional space. Leave a
         * generous unallocated reserve so later full-shard COW can succeed. */
        if (available_bytes < new_bytes + new_bytes / 10U + reserve_bytes(new_bytes)) {
            return ESP_ERR_NO_MEM;
        }
        image->creating = true;
    } else {
        return err;
    }
    image->buffer = heap_caps_malloc(USBD_IMAGE_CHUNK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!image->buffer) {
        return ESP_ERR_NO_MEM;
    }
    if (image->creating) {
        image->modified = true;
        err = ensure_parent(path);
        if (err == ESP_OK && mkdir(image->path, 0775) != 0) {
            err = ESP_FAIL;
        }
        if (err == ESP_OK) {
            err = allocate_shards(image);
        }
        if (err != ESP_OK) {
            usbd_image_close(image);
            return err;
        }
        *created = true;
    }
    return ESP_OK;
}

static bool valid_io(const usbd_image_t *image, uint64_t offset, const void *buffer, size_t length)
{
    return image && image->buffer && (buffer || !length) && offset <= image->bytes &&
           length <= image->bytes - offset;
}

esp_err_t usbd_image_read(usbd_image_t *image, uint64_t offset, void *buffer, size_t length)
{
    if (!valid_io(image, offset, buffer, length)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t *out = buffer;
    while (length) {
        size_t within = (size_t)(offset % USBD_IMAGE_CHUNK_BYTES);
        size_t n = USBD_IMAGE_CHUNK_BYTES - within;
        if (n > length) n = length;
        esp_err_t err = select_chunk(image, (uint32_t)(offset / USBD_IMAGE_CHUNK_BYTES));
        if (err != ESP_OK) return err;
        if (image->log_present && !image->loaded) {
            err = ensure_loaded(image);
            if (err != ESP_OK) return err;
        }
        if (image->loaded) {
            memcpy(out, image->buffer + within, n);
        } else {
            err = read_exact(image->fd, out, n, (off_t)within);
            if (err != ESP_OK) return err;
        }
        out += n;
        offset += n;
        length -= n;
    }
    return ESP_OK;
}

esp_err_t usbd_image_write(usbd_image_t *image, uint64_t offset, const void *buffer, size_t length)
{
    if (!valid_io(image, offset, buffer, length)) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t *in = buffer;
    while (length) {
        size_t within = (size_t)(offset % USBD_IMAGE_CHUNK_BYTES);
        size_t n = USBD_IMAGE_CHUNK_BYTES - within;
        if (n > length) n = length;
        esp_err_t err = select_chunk(image, (uint32_t)(offset / USBD_IMAGE_CHUNK_BYTES));
        if (err != ESP_OK) return err;
        err = ensure_loaded(image);
        if (err != ESP_OK) return err;
        memcpy(image->buffer + within, in, n);
        unsigned first = (unsigned)(within / USBD_IMAGE_SECTOR_BYTES);
        unsigned last = (unsigned)((within + n - 1U) / USBD_IMAGE_SECTOR_BYTES);
        for (unsigned sector = first; sector <= last; ++sector) {
            image->dirty_sectors[sector / 64U] |= 1ULL << (sector % 64U);
        }
        image->dirty = true;
        in += n;
        offset += n;
        length -= n;
    }
    return ESP_OK;
}

esp_err_t usbd_image_sync(usbd_image_t *image)
{
    if (!image || !image->buffer) {
        return ESP_ERR_INVALID_STATE;
    }
    return flush_chunk(image);
}

static esp_err_t fat_boot_geometry(const uint8_t *boot, uint64_t available_sectors)
{
    uint32_t total = get16(boot + 19);
    if (!total) total = get32(boot + 32);
    uint32_t fat16_size = get16(boot + 22);
    uint32_t fat_size = fat16_size;
    if (!fat_size) fat_size = get32(boot + 36);
    uint32_t root_entries = get16(boot + 17);
    uint32_t cluster = boot[13];
    uint64_t first_data = get16(boot + 14) + (uint64_t)boot[16] * fat_size +
                          ((uint64_t)root_entries * 32U + 511U) / 512U;
    if ((boot[0] != 0xeb && boot[0] != 0xe9) || boot[510] != 0x55 || boot[511] != 0xaa ||
        get16(boot + 11) != USBD_IMAGE_SECTOR_BYTES || !cluster || cluster > 128 ||
        (cluster & (cluster - 1)) || !get16(boot + 14) || (boot[16] != 1 && boot[16] != 2) ||
        !fat_size || total > available_sectors || first_data >= total) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    uint32_t clusters = (uint32_t)((total - first_data) / cluster);
    /* The ASCII filesystem-type field is informational. Derive the FAT type
     * from the cluster count and reject layouts whose table cannot address it. */
    uint64_t entries;
    if (clusters < 65525) {
        if (!fat16_size || !root_entries || root_entries % 16U) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        uint64_t fat_bytes = (uint64_t)fat_size * USBD_IMAGE_SECTOR_BYTES;
        entries = clusters < 4085 ? fat_bytes * 2U / 3U : fat_bytes / 2U;
    } else {
        uint32_t root = get32(boot + 44);
        uint16_t flags = get16(boot + 40);
        if (fat16_size || root_entries || get16(boot + 42) || root < 2 || root > clusters + 1U ||
            ((flags & 0x80U) && (flags & 0x0fU) >= boot[16])) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        entries = (uint64_t)fat_size * USBD_IMAGE_SECTOR_BYTES / 4U;
    }
    if (!clusters || entries < (uint64_t)clusters + 2U) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

static bool primary_fat_type(uint8_t type)
{
    switch (type) {
    case 0x01: case 0x04: case 0x06: /* FAT12 and FAT16 */
    case 0x0b: case 0x0c: case 0x0e: /* FAT32 and LBA FAT16 */
        return true;
    default:
        return false;
    }
}

esp_err_t usbd_image_validate_fat(usbd_image_t *image)
{
    uint8_t boot[USBD_IMAGE_SECTOR_BYTES];
    esp_err_t err = usbd_image_read(image, 0, boot, sizeof(boot));
    if (err != ESP_OK) return err;
    uint64_t sectors = image->bytes / USBD_IMAGE_SECTOR_BYTES;
    if (fat_boot_geometry(boot, sectors) == ESP_OK) return ESP_OK;
    if (boot[510] != 0x55 || boot[511] != 0xaa) return ESP_ERR_INVALID_RESPONSE;

    /* A PC may replace the original superfloppy with a primary MBR FAT
     * partition. Keep exporting the entire image; validation changes no LBAs. */
    bool found = false;
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t *entry = boot + 446U + i * 16U;
        if (!primary_fat_type(entry[4])) continue;
        uint64_t start = get32(entry + 8);
        uint64_t length = get32(entry + 12);
        if ((entry[0] != 0 && entry[0] != 0x80) || !start || !length ||
            start >= sectors || length > sectors - start) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        uint8_t partition_boot[USBD_IMAGE_SECTOR_BYTES];
        err = usbd_image_read(image, start * USBD_IMAGE_SECTOR_BYTES,
                              partition_boot, sizeof(partition_boot));
        if (err != ESP_OK) return err;
        err = fat_boot_geometry(partition_boot, length);
        if (err != ESP_OK) return err;
        found = true;
    }
    return found ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t usbd_image_commit(usbd_image_t *image)
{
    if (!image || !image->buffer || !image->creating) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = usbd_image_sync(image);
    if (err != ESP_OK) return err;
    /* The descriptor may still name a staging shard during the directory rename. */
    err = close_chunk(image);
    if (err != ESP_OK) return err;
    uint8_t manifest[MANIFEST_BYTES];
    make_manifest(image, 2, manifest);
    char pending[FILE_PATH_BYTES], final[FILE_PATH_BYTES];
    snprintf(pending, sizeof(pending), "%s/manifest.tmp", image->path);
    snprintf(final, sizeof(final), "%s/manifest.bin", image->path);
    int fd = open(pending, O_WRONLY | O_CREAT | O_EXCL, 0664);
    if (fd < 0) return ESP_FAIL;
    err = write_exact(fd, manifest, sizeof(manifest), 0);
    if (err == ESP_OK && fsync(fd) != 0) err = ESP_FAIL;
    if (close(fd) != 0 && err == ESP_OK) err = ESP_FAIL;
    if (err != ESP_OK) return err;
    if (rename(pending, final) != 0) return ESP_FAIL;
    struct stat st;
    err = path_stat(image->final_path, &st);
    if (err != ESP_ERR_NOT_FOUND) return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
    if (rename(image->path, image->final_path) != 0) return ESP_FAIL;
    snprintf(image->path, sizeof(image->path), "%s", image->final_path);
    image->creating = false;
    image->manifest_version = 2;
    return ESP_OK;
}

esp_err_t usbd_image_close(usbd_image_t *image)
{
    if (!image) return ESP_ERR_INVALID_ARG;
    esp_err_t err = image->buffer ? flush_chunk(image) : ESP_OK;
    if (image->buffer) {
        /* Never let close(log_fd) implicitly sync unacknowledged records after
         * a failed flush/fsync: truncate back to the last durable record first. */
        if (err != ESP_OK && image->log_fd >= 0 && image->log_writable && image->log_tail) {
            (void)ftruncate(image->log_fd, (off_t)image->log_records * USBD_IMAGE_LOG_RECORD_BYTES);
        }
        esp_err_t closed = close_chunk(image);
        if (err == ESP_OK) err = closed;
    }
    heap_caps_free(image->buffer);
    memset(image, 0, sizeof(*image));
    image->fd = -1;
    image->log_fd = -1;
    return err;
}
