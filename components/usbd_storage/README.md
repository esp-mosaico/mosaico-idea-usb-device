# usbd_storage

Retained NAND backing for PORT's writable USB drive. The default disk is
**32 MiB**, with 512-byte logical sectors and FAT16. It works with the existing
Mosaico HOST FAT driver and standard computer MSC drivers; no application
driver is required on the host.

## Use from an application

Add `usbd_storage` to the component's `PRIV_REQUIRES` and serialize calls on one
owner task:

```c
#include "usbd_storage.h"

/* Optional: isolate image path and capacity for another application. */
const usbd_storage_config_t cfg = {
    .image_dir = "/nand/my-app/udisk",
    .size_bytes = 16ULL * 1024 * 1024,
};
ESP_ERROR_CHECK(usbd_storage_configure(&cfg));

uint32_t sectors;
esp_err_t err = usbd_storage_open(&sectors);
if (err == ESP_OK) {
    /* Read/write offsets and lengths are in bytes, including partial sectors. */
    err = usbd_storage_sync();
    esp_err_t closed = usbd_storage_close();
    if (err == ESP_OK) err = closed;
}
```

For USB export, register the callbacks through
[`usbx_storage.h`](../usbx/include/usbx_storage.h); `main/usbd_gsp.c` contains
the concrete adapter. The USB owner opens the volume on entry, syncs writes
before acknowledging them, and closes it before leaving STORAGE. Do not mount
the exported FAT filesystem locally while a USB host owns it.

## Layout and ownership

- `usbd_storage_nand.c` initializes SPI NAND using BSP pin definitions and QIO,
  probes the existing LittleFS geometry through callbacks that cannot write,
  and mounts `/nand` without formatting or growing it. Only command-only page
  loads and READY status reads use SPI polling; payloads keep the DMA path.
- `usbd_storage_blockdev.c` preserves NAND geometry while coalescing a logical
  erase followed by the same full-page overwrite. Unmatched erases are flushed
  before other mutations, sync or release. A coherent 64 KiB read cache reduces
  repeated logical-page lookups without acknowledging buffered writes.
  Its optional 16-byte read granularity lets LittleFS scan CTZ pointers without
  loading a whole 2 KiB data page. Block size, write/erase size and capacity stay
  unchanged. Only a 16-byte chain-head read skips the full cache fill; directory
  fields and other slices fill/reuse their page, avoiding many tiny NAND loads.
  Cache allocation failure retains the original read geometry.
- `usbd_storage_nand_slice_impl.h` is included only in a generated copy of the
  exact-pinned NAND driver's translation unit. It resolves logical pages under
  the original NAND mutex, then reads the requested physical slice. Any corrected
  ECC requests the existing full-page read/refresh path after releasing that
  mutex. Unmapped pages read as `0xff`; errors propagate without acknowledgement.
- The allocator checkpoint preserves the complete LittleFS lookahead bitmap and
  its `start/size/next/ckpoint` cursor. `usbd_storage_allocator.c` stores one blob
  in app NVS (`usbd_alloc/la_state`) only after files and NAND close successfully.
  Restore verifies schema/CRC, geometry, clean state and SHA-256 of both complete
  blocks of every metadata pair. Recovery edits or any mismatch retain the
  normal allocation scan. No NAND cache file is created or filesystem reformatted.
  The first scan must populate a useful free window before a checkpoint can be
  saved. Later cold mounts reuse it; exhausting that window may still rescan.
  NVS or memory failures disable this optional cache without erasing other data.
- `usbd_storage_metadata.c` bounds repeated Dhara metadata lookups with a
  four-way PSRAM read cache of 256 physical 2 KiB pages (about 516 KiB). A
  132-byte metadata request fills its physical page once, allowing adjacent
  slots to share the NAND load/wait cycle. Only successful ECC-OK reads enter
  it; hits restore that ECC status. Other page sizes retain uncached reads.
  Program, copy, erase and bad-block
  marking invalidate affected pages before the real operation, including on
  failure. Session close frees it; allocation failure keeps uncached I/O.
  Build-time source hashes guard the private NAND API and mutation points.
- `usbd_storage_image.c` owns `/nand/usb-port/udisk`. Each 64 KiB shard is a
  regular LittleFS file; groups contain 16 files. One 64 KiB PSRAM cache merges
  the base with CRC-checked sector records in its matching `.log`. Small writes
  append only changed sectors and fsync them. A shard log is bounded at 128 KiB;
  overflow fsyncs the merged base before removing the replayable log. This
  occasional compaction still has a larger COW cost. The cache is freed on close.
- A new disk is fully allocated in `udisk.init`, formatted using ESP-IDF's
  public FatFS diskio adapter, synced, and committed by a versioned manifest
  and directory rename. Existing or interrupted directories are never erased
  or automatically reformatted.
- Existing FAT boot geometry and primary MBR FAT partitions are validated
  without mutation. GPT, extended partitions and exFAT are unsupported; an
  unsupported or damaged disk is reported unavailable with its bytes retained.

`CONFIG_USBD_STORAGE_MIB` selects **new** disk capacity (4–96 MiB, default 32).
Existing disks retain their manifest capacity. Creation checks free NAND space
for the complete disk plus metadata and COW reserve; the first entry therefore
takes longer than later entries. Failed initialization leaves its staging data
for explicit diagnosis rather than deleting possible user data.

Reopening validates the manifest and FAT geometry without traversing the whole
NAND filesystem or statting every preallocated shard. Each shard's type and
length are checked before access; missing or damaged shards produce I/O errors
without being recreated. Existing-volume writes propagate allocation failures.

The first write upgrades an existing v1 manifest atomically to v2 before adding
sector records. New volumes use v2 directly. Older firmware rejects v2 instead
of ignoring newer sector values. Base `.bin`, overlay `.log` and manifest files
must be retained together; removing a log discards authoritative sector values.
An incomplete final record may be replaced after its complete prefix is checked;
complete records with invalid addresses or CRCs fail closed.

The exact-pinned Dhara correction is generated into the build directory. It
retains the original GC ratio, capacity, trigger and maximum iteration count,
but stops a GC batch when its original admission threshold is satisfied.
Dependency sources are never edited. LittleFS COW and NAND GC can still affect
latency; Mosaico HOST retains a bounded 30-second MSC bulk deadline. Successful
USB writes always require image fsync and NAND sync before acknowledgement.

`usbd_storage_diagnostics()` provides a read-only snapshot of mount stages,
read/write/sync durations and NAND command counts. It does no filesystem work
and may be called from another task. PORT exposes the same snapshot through
Iris service `0x1001`, method `11` (empty request).

The project keeps NAND BDL enabled and LittleFS name/cache/lookahead settings
compatible with Recovery in `sdkconfig.defaults`. No NOR partition-table or
Recovery filesystem changes are needed. The public interface returns I/O and
close errors; a caller must not report a successful save after an error.

## Host use and focused checks

Choose **U 盘 / USB drive** on PORT. The host can create folders and store files.
Eject on a computer before switching modes or unplugging; a device-side sync
cannot flush the host's filesystem cache. The UI honors the host removal lock
and shows actual capacity, read/write counters, errors and eject state.

Mosaico HOST already supports copying its library to `PLUG/` and browsing or
playing nested audio files. It has no host eject command; finish copying and
stop playback before confirming a PORT mode change.

- `python3 components/usbd_storage/tests/test_image.py`: retained data, shard
  boundaries, error handling and rejection without altering existing content.
- `python3 components/usbd_storage/tests/test_blockdev.py`: production facade
  persistence/cache/failure handling and actual pinned Dhara GC/capacity checks.
- `python3 components/usbd_storage/tests/test_metadata.py`: pinned NAND metadata
  cache ECC, invalidation, ownership and allocation-fallback checks.
- `python3 components/usbd_storage/tests/test_allocator.py`: actual pinned
  LittleFS first-allocation read volume, old-format retained data/remount,
  slice bounds, full-page ECC fallback and cache-allocation fallback; checkpoint
  restore without CTZ traversal, cursor preservation and stale/corrupt rejection.
- `python3 components/usbd_storage/tests/test_slice.py`: the actual NAND slice
  helper with pinned private types, mapping errors, ECC and mutex ownership.
- `sh components/usbx/tests/test.sh --storage`: actual MSC callbacks, durability
  errors, bounds, eject/reset and High/Full Speed descriptors.
- `tools/build_host.sh` followed by `python3 tools/sim_walk.py --journey storage`:
  native bilingual controls and switching behavior.

Hardware validation must additionally mount the real disk, copy files, reopen
it and play audio through the Files page. Native checks alone cannot establish
USB timing, NAND persistence or computer-driver compatibility.
