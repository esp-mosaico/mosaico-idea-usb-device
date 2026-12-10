---
name: esp-mosaico-usb-device-kit
description: >-
  Open-source reusable ESP32-S31 / ESP-Mosaico USB Device & modular component
  kit extracted from PORT (`usb-device`). Activate whenever building, porting,
  reusing, or debugging ESP-Mosaico or ESP32-S31 firmware that needs:
  single-port runtime-switchable High-Speed USB Device functions (`usbx`:
  udisp RGB565 secondary display + 5-point HID touch + UAC2, UAC1 HS sound card
  with 16.16 feedback & ES8311 + Goertzel spectrum, dual UVC MJPEG webcam,
  HID mouse/keyboard/macro pad, CDC-NCM USB-WiFi L2 Ethernet bridge, USB MSC
  FAT16 drive), ESP32-S31 DWC2 Slave ISO / IRQ3 / disconnect lifecycle patches,
  safe zero-format `/nand` SPI-NAND FAT disk coexistence with Vibe Mode plus
  Dhara GC / metadata ECC / allocator checkpoint (`usbd_storage`), serialized
  hardware JPEG encoding (`usbd_jpeg`), DVP OV3640/SC101IOT camera capture &
  PSRAM preview/vision/IMU (`usbd_camera`, `usbd_cam`), callback-driven
  hardware-JPEG ESP-Iris screenshots (`usbd_screen`), Vibe Mode shared defaults
  inheritance & AI/Boot keys/haptics (`usbd_board`), non-blocking Wi-Fi STA +
  USB-WiFi MAC handover (`usbd_net`), CO5300 GSP display (`app_display`), pure-C
  480x480 RGB565 UI + vendored VUI Wi-Fi + zero-hardware host simulator
  (`usbd_ui`), or the macOS virtual-display companion app (`PORT Display`).
---

# ESP-Mosaico USB Device & Modular Component Kit

This open-source skill lives directly inside the repository at
`.agents/skills/esp-mosaico-usb-device-kit/` (with a `.claude/skills/` symlink)
so any developer or AI agent cloning this repo can discover, inspect, and reuse
its **11 acyclic ESP-IDF components** without local machine dependencies.

- **Open-source repository**: https://github.com/esp-mosaico/mosaico-idea-usb-device
- **Repository components root**: `components/` (relative to the cloned `mosaico-idea-usb-device` repo root)
- **Thin application composition example**: `main/main.c` + `main/usbd_gsp.c`
- **Build-time SDK / camera patches**: `tools/cmake/` + `tools/patch_*.py`
- **Companion macOS virtual-display host**: `tools/port_display/`
- **Target hardware**: ESP32-S31 (16 MiB QIO Flash, PSRAM, 128 MiB SPI-NAND, 480×480 CO5300 OLED, ES8311 codec, HS USB-C OTG, optional DVP camera module)
- **Multi-agent install / cross-repo reuse**: see [references/install.md](references/install.md)

---

## 1. Acyclic Component Architecture (DAG)

All drivers, USB device classes, storage, camera capture, network bridging, and
board services live in `components/` with zero circular dependencies. `main/`
contains only two thin composition files (`main.c` and `usbd_gsp.c`).

```text
Tier 0 (Zero-dependency pure C value types — shared by device & host simulator)
  └─ usbd_types        usbd_types.h (modes, snapshots, Wi-Fi AP/join state, lang)

Tier 1 (Zero usbd_ui or main/ dependency — drop directly into any ESP-Mosaico / S31 project)
  ├─ usbx              ← (independent; wraps TinyUSB + S31 DWC2/UAC1/UVC build patches)
  │                      DISPLAY (udisp+HID+UAC2), AUDIO (UAC1 HS+ES8311), CAMERA (dual UVC),
  │                      INPUT (HID), NETWORK (CDC-NCM), STORAGE (MSC) + runtime switching
  ├─ usbd_jpeg         ← (independent; esp_driver_jpeg)
  │                      Serialized S31 HW JPEG encoder (RGB565 4:4:4/4:2:2 & UYVY 4:2:2)
  │                      + DMA/cache-aligned PSRAM allocator
  ├─ usbd_storage      ← (independent; spi_nand_flash, littlefs, fatfs, bsp)
  │                      32 MiB FAT16 disk on retained /nand (zero-format Vibe Mode coexistence),
  │                      64 KiB shards, CRC32 overlay log, 64 KiB read cache, 16 B CTZ slices,
  │                      Dhara GC progress, metadata ECC cache, allocator checkpoint
  ├─ usbd_camera       ← (independent; mosaico_module_camera, esp_new_jpeg, ppa)
  │                      DVP OV3640/SC101IOT helpers, capture pool/clock/recovery, PSRAM-wrapped
  │                      software JPEG decoder, YUV pack, factory vision (motion/RGB) & BMI270 IMU
  ├─ app_display       ← (independent; esp-gsp, esp-mosaico-bsp)
  │                      CO5300 480x480 QSPI OLED + touch + GSP presenter adapter
  ├─ usbd_board        ← usbd_types (+ bsp, esp_mosaico_app_recovery, nvs_flash)
  │                      AI & Boot (GPIO61) keys, haptic timer, brightness, Vibe Mode
  │                      sysmeta/shared inheritance, MAC device name, configurable NVS u8/blobs
  ├─ usbd_net          ← usbd_types (+ optional usbx, esp_wifi, esp_netif, mdns, esp_iris, recovery)
  │                      Standalone non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS/SNTP;
  │                      automatically enables CDC-NCM USB-WiFi L2 bridge when `usbx` is present
  └─ usbd_screen       ← usbd_jpeg (+ esp_iris, esp_timer)
                         Callback-driven HW-JPEG ESP-Iris screenshot backend (optional alt JPEG)

Tier 2 (UI & Dual-Stream Camera Orchestration)
  ├─ usbd_ui           ← usbd_types (+ vendored vibe_vui)
  │                      Pure-C 480x480 RGB565 UI + usbd_gfx + vendored VUI Wi-Fi renderer +
  │                      versioned input prefs + host preview library (`build_host.sh`)
  └─ usbd_cam          ← usbd_types, usbd_ui, usbd_camera, usbd_jpeg, usbx (+ esp_video, module_mgr)
                         Dual UVC stream service (CAM 1 sensor + CAM 2 Sign), single capture owner,
                         async PSRAM preview worker, loan drain & teardown recovery
```

---

## 2. Pick-and-Choose Recipes

Copy only the smallest closed component subset your target project needs—never
drag in `main/` or `usbd_ui` unless you specifically want PORT's UI:

| Capability Needed | Minimal Components | Reference Doc |
| --- | --- | --- |
| Multi-function HS USB Device (Display / Audio / Camera / HID / NCM / MSC) | `usbx` (keep `tusb/` + `tools/`!) | [references/usb-device-stack.md](references/usb-device-stack.md) |
| Custom UVC MJPEG webcam from your own image source | `usbx` + `usbd_jpeg` | [references/usb-device-stack.md](references/usb-device-stack.md) |
| Safe writable USB MSC / FAT16 disk on `/nand` alongside Vibe Mode | `usbd_storage` (+ `usbx` for USB MSC; keep `cmake/` + `tools/`!) | [references/storage-and-camera.md](references/storage-and-camera.md) |
| Serialized S31 HW JPEG encoder + DMA-aligned PSRAM buffers | `usbd_jpeg` | [references/storage-and-camera.md](references/storage-and-camera.md) |
| DVP OV3640/SC101IOT capture, PSRAM preview decode, vision/IMU | `usbd_camera` + `tools/cmake/camera_*.cmake` (+ `usbd_cam` for full service) | [references/storage-and-camera.md](references/storage-and-camera.md) |
| Callback-driven ESP-Iris HW-JPEG screenshots (zero UI/GSP coupling) | `usbd_jpeg` + `usbd_screen` | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |
| AI/Boot keys, 10 ms haptics, brightness, Vibe Mode defaults, NVS blobs | `usbd_types` + `usbd_board` | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |
| Non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS/SNTP (no USB) | `usbd_types` + `usbd_net` (`--recipe wifi`) | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |
| Wi-Fi STA + USB CDC-NCM L2 Ethernet bridge | `usbd_types` + `usbx` + `usbd_net` (`--recipe net-bridge`) | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |
| CO5300 OLED + touch + GSP display setup | `app_display` | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |
| Pure-C RGB565 UI + vendored VUI Wi-Fi + zero-hardware host simulator | `usbd_types` + `usbd_ui` + `tools/build_host.sh` + `tools/prepare_vui_capacity.py` | [references/board-net-screen-ui.md](references/board-net-screen-ui.md) |

---

## 3. Export Components to Another Project (Portable CLI)

Use the bundled zero-dependency exporter [scripts/export_components.py](scripts/export_components.py).
It auto-locates the repository root relative to itself (or accepts `--source-repo`
if you copied the skill standalone), computes the acyclic dependency closure,
preserves required CMake patch scripts, and prints exact `PRIV_REQUIRES`,
`CMakeLists.txt`, `idf_component.yml`, and `sdkconfig.defaults` snippets:

```bash
# Run from the cloned usb-device repository root (or pass --source-repo /path/to/usb-device):
TOOL=".agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py"

# 1. List all components and recipes
python3 "$TOOL" --list

# 2. Preview dependency closure and required config without writing files
python3 "$TOOL" --recipe usb-storage --dry-run

# 3. Export a recipe (or explicit --components) into another ESP-IDF project
python3 "$TOOL" --recipe usb-device --target /path/to/target_project
python3 "$TOOL" --recipe wifi --target /path/to/target_project
python3 "$TOOL" --components usbd_screen usbd_board --target /path/to/target_project
```

### Zero-Source-Edit Customization APIs
Every Tier-1 component exposes an optional config API so reusing projects never
need to fork component `.c` files:
- `usbx_set_identity(manufacturer, product_names)` — override USB Manufacturer & per-mode Product strings
- `usbd_storage_configure(&cfg)` — isolate `/nand/<app>/...` directory and disk capacity
- `usbd_board_init_with_config(&cfg)` — isolate NVS namespace, default brightness, and haptic duration
- `usbd_net_start_with_config(&cfg)` — isolate NVS namespace, mDNS prefix, SNTP/TZ, and bridge stop datagram (works standalone without `usbx`)
- `usbd_screen_start(&cfg)` — inject app RGB565 snapshot callback + optional alternate JPEG callback

### Standard Boot Assembly Order (reference: `main/main.c`)
1. `heap_caps_register_failed_alloc_callback(...)`
2. `esp_iris_boot_probe()`
3. `nvs_flash_init()` (never erase `sysmeta`)
4. `iris_ota_support_start()` (keep Recovery reachable even if UI/display fails)
5. `ui_bundle_open()` → `app_display_init()` → `esp_gsp_esp_lcd_start()`
6. `usbd_board_init()` → `usbx_storage_configure()` → `usbx_init()` → `usbd_cam_init()` → `usbx_switch()`
7. `usbd_screen_start(&screen_cfg)` (passes app's RGB565 snapshot callback + optional alt-JPEG callback)
8. `usbd_net_start()` (starts Wi-Fi STA / mDNS / SNTP / CDC-NCM bridge hooks)

---

## 4. Non-Negotiable Engineering Invariants

- **Never edit `managed_components/` in place**: All TinyUSB (DWC2 Slave ISO, IRQ3, UAC1 HS 16.16 feedback, UVC probe defaults), Dhara GC, LittleFS slice-read, SPI-NAND metadata cache, and DVP camera backports are generated into `${CMAKE_BINARY_DIR}` via CMake scripts or guarded with SHA-256 checks + linker `--wrap`. Pin exact versions (`espressif/dhara ==1.1.0`, `espressif/spi_nand_flash ==1.4.4`) in `main/idf_component.yml`.
- **No DMA or Flash writes on PSRAM stacks**: Keep SPI/USB/JPEG DMA buffers in `usbd_jpeg_alloc` / heap allocations with proper cache alignment, never on task stacks; keep NVS/Flash writes off PSRAM-backed worker stacks (`usbd_cam` preview task).
- **Zero-format `/nand` coexistence**: `usbd_storage` mounts `/nand` strictly with `format_if_mount_failed=false` and isolates its backing image under `/nand/usb-port/udisk` with `max(size/4, 8 MiB)` free-space reserve so Vibe Mode and `/nand/ideas/` are never disturbed.
- **USB vs ESP-Iris transport rule**: Because `usbx` owns OTG HS USB, always disable `CONFIG_ESP_IRIS_TRANSPORT_USB` and `CONFIG_ESP_IRIS_TRANSPORT_USB_SERIAL_JTAG`. Default public builds to **UART0** (`sdkconfig.iris.uart.defaults`); `sdkconfig.iris.tcp.defaults` disables TCP pairing and must **never** be shipped publicly.
- **24 KiB bootloader window on pinned IDF `7b9cc1ac` + `mosaico-tools` v0.4.x**: Keep `sdkconfig.bootloader.defaults` (`CONFIG_BOOTLOADER_LOG_LEVEL_NONE=y`) appended after `mosaico_idf_project.cmake` so the v0.4.x splash bootloader stays comfortably under `0x6000` (19.3 KiB vs 24 KiB limit) without dropping QIO, rollback, NVS intent, or LCD splash.
- **Run offline ASan/UBSan host tests before touching hardware**:
  - USB stack: `bash components/usbx/tests/test.sh`
  - NAND storage: `python3 components/usbd_storage/tests/test_{image,blockdev,allocator,metadata,slice}.py`
  - Camera: `python3 tools/test_camera.py`
  - UI simulator: `bash tools/build_host.sh && python3 tools/sim_walk.py`
  - macOS companion app: `bash tools/port_display/test.sh`
