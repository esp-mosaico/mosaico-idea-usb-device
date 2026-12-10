# USB Device Stack (`usbx`) & macOS Companion Host (`PORT Display`)

## 1. Architecture & Runtime Mode Switching

`components/usbx/` implements a **single-port, runtime-switchable High-Speed
USB Device stack** on ESP32-S31 OTG USB (VID `0x303A`). Only one function is
exposed at a time; switching detaches the bus (`tud_disconnect`), waits for
clean DWC2 endpoint/FIFO teardown, updates active descriptors & PID, and
re-attaches (`tud_connect`) without rebooting the chip.

| Mode (`usbx_mode_t`) | PID | USB Interfaces | Public Header |
| --- | --- | --- | --- |
| `USBX_DISPLAY` | `0x2986` | Vendor `udisp` RGB565 + 5-pt HID Touch + UAC2 speaker/mic | `usbx_display.h`, `usbx_audio.h` |
| `USBX_AUDIO` | `0x82A5` | UAC1 HS sound card (48 kHz / 16-bit stereo, 16.16 feedback) | `usbx_audio.h` |
| `USBX_CAMERA` | `0x82A2` | Dual UVC MJPEG (`ESP-Mosaico Sign` + `ESP-Mosaico Camera`) | `usbx_camera.h` |
| `USBX_INPUT` | `0x82A3` | HID mouse + keyboard + consumer control | `usbx_hid.h` |
| `USBX_NETWORK` | `0x82A4` | CDC-NCM Ethernet card (uses Wi-Fi STA MAC) | `usbx_net.h` |
| `USBX_STORAGE` | `0x82A6` | USB MSC 512-byte block device (FAT16 on `/nand`) | `usbx_storage.h` |

**Why per-function PIDs matter**: Windows and macOS cache class/driver bindings
per `(VID, PID)`. Reusing one PID across different descriptors breaks driver
re-binding after runtime switching. `0x2986` is preserved for Espressif's
Windows IDD driver (`usb_extend_screen`).

**Customizing USB strings without editing `usbx_desc.c`**:
```c
static const char *const k_names[USBX__COUNT] = {
    [USBX_AUDIO] = "MyApp USB Mic",
    [USBX_INPUT] = "MyApp Macro Pad",
};
usbx_set_identity("MyOrg", k_names);
ESP_ERROR_CHECK(usbx_init());
```

## 2. Build-Time TinyUSB & DWC2 Patches (Do Not Skip!)

`components/usbx/CMakeLists.txt` generates patched copies of four TinyUSB
sources inside `${CMAKE_CURRENT_BINARY_DIR}/tinyusb/` without modifying
`managed_components/espressif__tinyusb`. Every patch verifies input SHA-256
and fails closed if TinyUSB changes:

1. **UAC1 High-Speed 16.16 Feedback** (`tools/patch_audio_uac1.py`):
   - Stock TinyUSB's UAC1 audio class emits 3-byte FS `10.14` feedback even on a High-Speed bus, causing host clock drift/glitches. The patch emits 4-byte HS `16.16` feedback when `TUSB_SPEED_HIGH`.
2. **UVC Initial `GET_CUR` Probe Defaults** (`tusb/usbx_uvc_defaults.inc`):
   - Stock TinyUSB leaves `bFrameIndex` / `dwFrameInterval` zeroed in `_init_vs_configuration` when multiple frame descriptors exist, causing host UVC probe rejection.
3. **DWC2 Slave ISO Engine** (`tools/patch_dwc2_iso.py` + `tusb/usbx_dwc2_iso.{h,inc}`):
   - On ESP32-S31, DWC2 internal DMA corrupts or stalls high-bandwidth ISO transfers (UVC + UAC). `usbx` runs ISO endpoints in Slave/FIFO mode while keeping bulk/interrupt/control stable. See `docs/dwc2-iso.md`.
4. **DWC2 Level-3 IRQ & Disconnect Lifecycle** (`tools/patch_dwc2_irq.py`, `tools/patch_dwc2_lifecycle.py`, `tusb/usbx_dwc2_lifecycle.inc`):
   - Raises USB OTG interrupt priority to Level 3 (preventing Wi-Fi/SPI jitter from dropping ISO microframes) and ensures `tud_disconnect()` cleanly quiesces active IN/OUT endpoints before re-enumeration. See `docs/usb-lifecycle.md`.

**Reusing `usbx` rule**: Always copy the entire `components/usbx/` directory
including `tusb/` and `tools/`, and keep `espressif/tinyusb` pinned to the
compatible revision recorded in `dependencies.lock`.

## 3. Per-Class Integration Patterns

### Custom UVC Camera Producer (`usbx_camera.h`)
You do **not** need `usbd_camera` or `usbd_cam` to stream JPEGs over USB:
1. Call `usbx_camera_set_prepare(cb, ctx)` to advertise supported formats/resolutions while detached.
2. Call `usbx_camera_set_done(cb, ctx)` to receive returned buffer loans.
3. Read the active commit generation with `usbx_camera_generation(stream)` and submit JPEG buffers via `usbx_camera_offer(...)`.
4. **Thread-safety rule**: `done` runs on the USB task. Never call `vTaskDelete`, stop a sensor, or free MMAP/DMA rings directly inside `done`—decrement loan counts or signal the producer owner task instead.

### Audio & Spectrum (`usbx_audio.h`)
- Drives ES8311 over I2S0 (APLL 256× MCLK, 48 kHz 16-bit stereo).
- `a.codec_mux` protects concurrent I2C mute/volume writes from USB control callbacks vs initialization.
- Precomputed Goertzel coefficients compute 24-band spectrum bars in `usbx_audio_state()` without calling `cosf()` per frame.
- `usbx_audio_local_mute(mic, muted)` supports local hardware mute layered over host mute.

### Display & Touch (`usbx_display.h`)
- Protocol: Espressif `usb_extend_screen` (`esp32s31udisp0_R480x480_Ergb16_Fps30_Bl500000`).
- Receives 480×480 RGB565 frames over vendor bulk OUT and delivers completed buffers to `usbx_display_set_sink(cb, ctx)`.
- Sends touch (`'T'`) and right-mouse/Boot-key (`'B'`) packets back over vendor bulk IN, plus standard 5-point HID touchscreen reports.

### Network CDC-NCM (`usbx_net.h`)
- Wraps TinyUSB's NCM class to track completed IN transfers and retry back-pressured TX frames when Wi-Fi frees buffers.
- Register RX/TX callbacks and pass the Wi-Fi station MAC (`usbx_net_set_mac`) before activating `USBX_NETWORK`.

### Mass Storage MSC (`usbx_storage.h`)
- Register a 5-callback backend (`open`, `read`, `write`, `sync`, `close`) via `usbx_storage_configure(&backend)` before `usbx_init()`.
- Every write is durably synced on host flush/eject and before mode exit; never mount the exported FAT volume locally while the host owns MSC.

## 4. Host Display Drivers & Companion Packaging (Windows & macOS)

Only `USBX_DISPLAY` (PID `0x2986`, protocol `esp-iot-solution` `usb_extend_screen`) requires host software. All other 5 modes (`AUDIO`, `CAMERA`, `INPUT`, `NETWORK`, `STORAGE`) use built-in OS class drivers.

- **Windows 10 / 11 (Espressif IDD driver)**:
  - Official signed installer: `https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe` (keep PID `0x2986` unchanged if relying on this driver).
  - Recommended open-source distribution: link the official Espressif CDN as primary and mirror the unmodified `.exe` + `SHA256SUMS.txt` in GitHub Releases (automated by `.github/workflows/release-display-host.yml`).
- **macOS 11+ (`tools/port_display/`)**:
  - Self-contained Objective-C + C menu-bar app using `CGVirtualDisplay` (480×480, declared 127×127 mm / ~96 ppi so WindowServer keeps it online), `CGDisplayStream` (60 Hz capture, newest-frame selection up to 30 fps), edge-aware RGB565 spatial dithering (`PortPixels.h`), and a 5 MB parser resync burst on connect.
  - Local dev build & install: `tools/port_display/build.sh --install` (creates a private self-signed signing keychain so macOS Screen Recording & Accessibility TCC permissions survive rebuilds).
  - Distributable packaging (`.dmg` + `.zip` + `SHA256SUMS.txt`, zero Homebrew dylib check): `tools/port_display/package.sh --arch native|universal --sign adhoc|developer-id|local`.
  - GitHub Release automation: `.github/workflows/release-display-host.yml` builds a Universal (`arm64` + `x86_64`) static-`libusb` `PORT Display.app` on `macos-latest`, signs & notarizes automatically when Apple Developer ID secrets are configured, or emits an ad-hoc build with `xattr -dr com.apple.quarantine` instructions.
  - Native regression without USB hardware: `bash tools/port_display/test.sh`.

## 5. Offline Verification

```bash
# Runs 211k+ descriptor/commit/payload/loan checks + 434 lifecycle checks under ASan/UBSan:
bash components/usbx/tests/test.sh
```
