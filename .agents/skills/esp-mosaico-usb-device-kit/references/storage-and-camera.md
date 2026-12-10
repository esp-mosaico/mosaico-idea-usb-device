# SPI-NAND Storage (`usbd_storage`), Hardware JPEG (`usbd_jpeg`), & Camera Pipeline (`usbd_camera`, `usbd_cam`)

## 1. Retained SPI-NAND Backing Disk (`usbd_storage`)

`components/usbd_storage/` exposes a writable **32 MiB FAT16 disk image**
(`512`-byte logical sectors) backed by the board's retained 128 MiB SPI-NAND
LittleFS (`/nand`) **without ever formatting or disturbing Vibe Mode or `/nand/ideas/`**.

### Key Engineering Mechanisms
- **Zero-format probe & mount** (`usbd_storage_nand.c`): initializes SPI-NAND via BSP QIO pins, probes existing LittleFS geometry through read-only callbacks, and mounts `/nand` strictly with `format_if_mount_failed=false`. Command-only page loads and READY polling use SPI polling; data payloads keep DMA.
- **Sharded backing + CRC32 overlay log** (`usbd_storage_image.c`): stores the disk under `/nand/usb-port/udisk` by default (customizable without editing component source via `usbd_storage_configure(&cfg)` for any `/nand/<app>/...` path and 4–96 MiB 64 KiB-aligned size) as 64 KiB shards (16 shards/subdir) plus a CRC32-protected overlay journal. Reserves `max(size/4, 8 MiB)` free space on `/nand`.
- **Coalescing blockdev + 64 KiB read cache + 16 B CTZ slice read** (`usbd_storage_blockdev.c` + `cmake/usbd_storage_slice.cmake`): coalesces erase+overwrite of the same logical page, caches hot 2 KiB pages, and allows LittleFS to scan 16-byte CTZ chain headers without fetching full 2 KiB NAND pages.
- **Pinned Dhara / SPI-NAND build-time optimizations** (`cmake/usbd_storage_gc.cmake`, `cmake/usbd_storage_allocator.cmake`, `usbd_storage_metadata.c`):
  - `--wrap=spi_device_transmit` observes only the owned NAND handle (passes unrelated SPI traffic through).
  - `--wrap=nand_{read,prog,erase_block,erase_chip,copy,mark_bad}` maintains a coherent metadata cache with ECC checks and SHA-256 ABI gates on `espressif__spi_nand_flash` (`==1.4.4`).
  - Dhara GC progress & allocator checkpoint reduce write amplification (`espressif__dhara` `==1.1.0`).

### Required Dependency Pins & Kconfig (`usbd_storage`)
```yaml
# main/idf_component.yml
dependencies:
  espressif/dhara: "==1.1.0"
  espressif/spi_nand_flash: "==1.4.4"
```
```ini
# sdkconfig.defaults
CONFIG_NAND_FLASH_ENABLE_BDL=y
CONFIG_LITTLEFS_OBJ_NAME_LEN=255
CONFIG_LITTLEFS_CACHE_SIZE=4096
CONFIG_LITTLEFS_LOOKAHEAD_SIZE=8192
CONFIG_LITTLEFS_MALLOC_STRATEGY_SPIRAM=y
# CONFIG_LITTLEFS_USE_MTIME is not set
```

### Offline Verification (`usbd_storage`)
```bash
python3 components/usbd_storage/tests/test_image.py
python3 components/usbd_storage/tests/test_blockdev.py
python3 components/usbd_storage/tests/test_allocator.py
python3 components/usbd_storage/tests/test_metadata.py
python3 components/usbd_storage/tests/test_slice.py
```

---

## 2. Serialized Hardware JPEG Encoder (`usbd_jpeg`)

`components/usbd_jpeg/` wraps ESP32-S31's single hardware JPEG encoder with an
internal mutex and cache/DMA-aligned PSRAM allocator:

- `usbd_jpeg_init()` — idempotent hardware encoder initialization.
- `usbd_jpeg_alloc(size, output, &allocated)` — aligned PSRAM buffer suitable for JPEG DMA (no internal RAM fallback).
- `usbd_jpeg_encode_rgb565(px, w, h, quality, full_chroma, out, cap, &size)` — `full_chroma=true` selects 4:4:4 sampling (crisp UI text for screenshots); `false` uses 4:2:2.
- `usbd_jpeg_encode_yuv422(uyvy, source_bytes, w, h, quality, out, cap, &size)` — tightly packed UYVY (`U,Y0,V,Y1`) to 4:2:2 JPEG. Handles the pinned S31 driver quirk where enum `JPEG_ENC_IN_RGB_ELEMENT_ORDER` / `YVYU` actually consumes UYVY bytes.

---

## 3. DVP Camera Pipeline (`usbd_camera` + `usbd_cam`)

Choose the integration depth you need:
- **Pure image/vision helpers only**: include `usbd_camera` (`factory_camera_preview.h`, `factory_vision.h`, `factory_imu.h`). Pure C + `libm`, zero hardware I/O, caller-owned buffers.
- **Full dual-stream UVC camera + async local preview**: include `usbd_camera` + `usbd_jpeg` + `usbx` + `usbd_cam` (+ `usbd_types` + `usbd_ui`).

### Architecture & Hardware Pitfalls
- **Single capture owner** (`components/usbd_cam/usbd_cam.c`): one dedicated task owns all DVP sensor handles (`OV3640` up to 2048×1536 JPEG, `SC101IOT` up to 1280×720 UYVY → HW JPEG), DMA/MMAP frame loans, and teardown recovery. Never stop sensors or free MMAP buffers from USB `done` callbacks.
- **PSRAM-wrapped software JPEG preview decoder** (`usbd_camera_jpeg_allocator.c`): links `--wrap=jpeg_calloc*` / `jpeg_free*` against pinned `espressif__esp_new_jpeg` (verified by archive SHA-256) so decoding 2048×1536 OV3640 frames for local 320×240 preview never exhausts internal SRAM.
- **Optional factory vision & IMU** (`factory_vision.c`, `factory_motion_bg.c`, `factory_imu.c`): motion detection and RGB color tracking allocate workspaces lazily only when explicitly enabled, and BMI270 IMU motion gating suppresses false motion alerts while the handheld board is moving.
- **Required build-time CMake backports** (include after `project()` in top-level `CMakeLists.txt`):
  - `tools/cmake/camera_dependencies.cmake` (verifies pinned IDF `esp_driver_cam` DVP stability patch SHA-256)
  - `tools/cmake/camera_power.cmake` (sensor power-on & RCC teardown release)
  - `tools/cmake/camera_dma.cmake` + `tools/cmake/camera_native.cmake` + `tools/cmake/camera_stream_buffers.cmake` (native HD/VGA formats & DMA buffer sizing)
  - `tools/cmake/module_descriptor.cmake` (left-slot expansion module detection)
  - `tools/cmake/i2c_lifecycle.cmake` (safe I2C bus lifecycle)
  - `tools/cmake/restart_dma.cmake` (stops DVP/USB DMA across S31 restart; generates under `${CMAKE_BINARY_DIR}/factory_restart/port/soc/esp32s31/system_internal.c` to stay compatible with `esp_iris/cmake/s31_restart.cmake`)

### Required Kconfig (`usbd_camera` / `usbd_cam`)
```ini
CONFIG_MOSAICO_MODULE_CAMERA=y
CONFIG_CAMERA_SC101IOT_DVP_YUV422_640X480_15FPS=y
CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_15FPS=y
CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_25FPS=y
CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_640X480_15FPS=y
CONFIG_CAMERA_SC101IOT_POWER_ON_DELAY_US=12000
CONFIG_CAMERA_OV3640=y
CONFIG_CAMERA_OV3640_AUTO_DETECT_DVP_INTERFACE_SENSOR=y
CONFIG_CAMERA_OV3640_DVP_YUV422_UYVY_640X480_30FPS=y
CONFIG_CAMERA_OV3640_DVP_JPEG_2048X1536_15FPS=y
CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_640X480_30FPS=y
CONFIG_ESP_VIDEO_ENABLE_DVP_VIDEO_DEVICE=y
CONFIG_I2C_ISR_IRAM_SAFE=y
CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION=y
CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y
```

### Offline Verification (`usbd_camera` / `usbd_cam`)
```bash
# Runs all 18 camera host suites (sensor, capture pool, recovery, JPEG preview, vision, IMU, etc.):
python3 tools/test_camera.py
```
