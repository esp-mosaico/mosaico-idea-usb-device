| Supported Targets | ESP32-S31 |
| ----------------- | --------- |

# ESP-Mosaico USB Device

* [中文版](./README_CN.md)

![ESP-Mosaico USB Device](docs/images/en/cover-hero.png)

**ESP-Mosaico USB Device** *(legacy codename: PORT)* turns an **ESP-Mosaico (ESP32-S31)** into a single-port, runtime-switchable **6-in-1 High-Speed USB peripheral**. Choose any function on the board's HOME screen and switch live with no reboot.

Current release: **v0.1.0** for ESP-Mosaico / ESP32-S31 ([Apache License 2.0](LICENSE) · [Changelog](CHANGELOG.md) · [macOS App Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest)).

> **Returning to Vibe Mode**: While USB Device runs, the board owns the High-Speed USB-C OTG port and does not enumerate as an ESP-Iris device. Return to Vibe Mode via **SETTINGS → Device Details → Vibe Mode**, or **hold the AI key while powering on**.

> **Runtime backward compatibility**: Preserves the NVS namespace `"port"`, SPI-NAND backing directory `/nand/usb-port/udisk`, UDP stop packet `"PORT STOP"`, USB VID/PIDs, and macOS `PORT Display.app` bundle ID so already-flashed devices upgrade without losing saved settings, disk data, or macOS TCC permissions.

---

## 6 High-Speed USB Modes

![ESP-Mosaico USB Device 6 Modes](docs/images/en/cover-modes.png)

Vendor ID `0x303A`. Each function uses its own Product ID so hosts never collide on cached driver bindings. The descriptors are **High Speed (480 Mbps)** only: connect through a USB 2.0 High Speed port or hub.

| # | Mode | What the PC sees | USB PID | macOS | Windows |
|---|---|---|---|---|---|
| 01 | **DISPLAY** | Vendor `udisp` display (480×480 RGB565), 5-point HID touch, UAC2 speaker + mic | `0x2986` | `PORT Display.app` ([Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) / `tools/port_display`) | Espressif signed IDD driver (see [DISPLAY](#display)) |
| 02 | **AUDIO** | UAC1 sound card, 48 kHz / 16-bit, stereo playback & capture over USB (board speaker is mono) | `0x82A5` | Built-in driver | Built-in driver |
| 03 | **CAMERA** | Dual UVC MJPEG streams: native-resolution sensor camera + VGA Sign/Draw canvas | `0x82A2` | Built-in driver (**primary camera only**) | Built-in driver (both cameras) |
| 04 | **INPUT** | HID trackpad (mouse), keyboard, consumer keys & customizable 3×3 macro keypad | `0x82A3` | Built-in driver | Built-in driver |
| 05 | **NETWORK** | CDC-NCM USB Ethernet card bridged at L2 to the board's Wi-Fi station | `0x82A4` | Built-in driver | Built-in `UsbNcm` driver (Windows 10/11) |
| 06 | **STORAGE** | USB MSC writable FAT16 drive (default 32 MiB on retained SPI-NAND) | `0x82A6` | Built-in driver | Built-in driver |

---

## Display Mode Drivers & Companion App

Only **DISPLAY** mode (`0x2986`) requires host software; **AUDIO**, **CAMERA**, **INPUT**, **NETWORK**, and **STORAGE** use built-in OS class drivers.

| Platform | Required Software | Download / Build |
|---|---|---|
| **Windows 10 / 11** | Espressif signed IDD virtual display driver (`esp-iot-solution` `usb_extend_screen`) | Official Espressif CDN: [xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) |
| **macOS 11+ (Apple Silicon & Intel)** | **PORT Display.app** menu-bar companion app (virtual 480×480 display + touch; no kernel extension) | Prebuilt Universal `.dmg`/`.zip` on [GitHub Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest), or build locally with `tools/port_display/build.sh --install` |
| **Linux** | No virtual-display host yet | Test card / region mirror script: `tools/port_mirror.py` |

> **macOS first-launch tip**: For community ad-hoc signed Release builds, if Gatekeeper blocks opening `PORT Display.app` after dragging it to `/Applications`, run once:
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> Then allow **Screen & System Audio Recording** (and **Accessibility** for touch control) in System Settings › Privacy & Security. Maintainers can publish Universal signed/notarized releases via [`.github/workflows/release-display-host.yml`](.github/workflows/release-display-host.yml) or package locally with `tools/port_display/package.sh`.

---

## Returning to Vibe Mode

While USB Device runs, the board owns the High-Speed USB-C OTG port and does not enumerate as an ESP-Iris device:

1. **In-app**: Open **SETTINGS → Device Details → Vibe Mode**.
2. **Hardware fallback**: Hold the **AI key while powering on** to boot Vibe Mode with USB Iris.

---

## Reusable Components & AI Agent Skill

All hardware drivers, USB device classes, safe SPI-NAND storage, camera capture, network bridging, and board services live under `components/` as an **11-component acyclic ESP-IDF DAG** (each with its own `idf_component.yml` and `README.md`), while `main/` contains only the thin composition root ([`main/main.c`](main/main.c) + [`main/usbd_gsp.c`](main/usbd_gsp.c)).

- **Component catalog & reuse guide**: [`components/README.md`](components/README.md)
- **Open-source cross-agent Skill**: [`.agents/skills/esp-mosaico-usb-device-kit/SKILL.md`](.agents/skills/esp-mosaico-usb-device-kit/SKILL.md) (also symlinked at `.claude/skills/esp-mosaico-usb-device-kit/`, with portable dependency exporter `scripts/export_components.py`)

```sh
# Install the open-source skill into another repository or agent:
npx skills add esp-mosaico/mosaico-idea-usb-device --skill esp-mosaico-usb-device-kit

# Or export only the minimal component closure you need:
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --list
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --recipe usb-storage --target /path/to/my-app
```

| Tier | Component | Responsibility | Public Entry |
|---|---|---|---|
| 0 | [`usbd_types`](components/usbd_types/README.md) | Zero-dependency shared value types (device & host simulator) | `usbd_types.h` |
| 1 | [`usbx`](components/usbx/README.md) | Single-port runtime-switchable HS USB Device stack (6 modes + S31 DWC2/UAC1/UVC patches, `usbx_set_identity`) | `usbx_core.h`, `usbx_*.h` |
| 1 | [`usbd_jpeg`](components/usbd_jpeg/README.md) | Serialized ESP32-S31 HW JPEG encoder (RGB565 & UYVY) + DMA-aligned PSRAM allocator | `usbd_jpeg.h` |
| 1 | [`usbd_storage`](components/usbd_storage/README.md) | Zero-format 32 MiB FAT16 disk on `/nand` (Vibe Mode safe, configurable dir/size, Dhara GC & ECC cache) | `usbd_storage.h` |
| 1 | [`usbd_camera`](components/usbd_camera/README.md) | DVP OV3640/SC101IOT capture helpers, PSRAM-wrapped SW JPEG preview, vision & BMI270 IMU | `factory_*.h`, `usbd_camera_*.h` |
| 1 | [`app_display`](components/app_display/README.md) | CO5300 480×480 QSPI OLED + touch + GSP presenter adapter | `app_display.h` |
| 1 | [`usbd_board`](components/usbd_board/README.md) | AI/Boot keys, haptic motor, brightness, Vibe Mode defaults, wear-checked NVS u8/blob helpers | `usbd_board.h` |
| 1 | [`usbd_net`](components/usbd_net/README.md) | Non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS/SNTP (+ optional `usbx` CDC-NCM L2 bridge) | `usbd_net.h` |
| 1 | [`usbd_screen`](components/usbd_screen/README.md) | Callback-driven HW-JPEG ESP-Iris screenshot backend (zero UI/GSP/camera coupling) | `usbd_screen.h` |
| 2 | [`usbd_ui`](components/usbd_ui/README.md) | Pure-C 480×480 RGB565 UI + vendored VUI Wi-Fi renderer + zero-hardware host simulator | `usbd_ui.h` |
| 2 | [`usbd_cam`](components/usbd_cam/README.md) | Dual-stream UVC camera service (CAM 1 sensor + CAM 2 Sign), single capture owner & async preview | `usbd_cam.h` |

---

## Using It

- **HOME** shows the active mode in a large card and the other modes below it. Open the active card for its controls, or choose another mode to switch. Leaving a mode that is streaming asks first; switching blocks repeated taps.
- **Back:** the round button top left, a swipe right from the left edge, or a short press of the **AI key**. On the full-screen PC picture in DISPLAY, touches go to the PC, so the AI key returns to the controls. The trackpad's touch surface also belongs to the PC; its header retains Back. The USB function keeps running.
- **SETTINGS** (gear on HOME): [Wi-Fi](#wi-fi), language (English / Simplified Chinese; initially follows Vibe Mode), brightness, symptom-based help, and device details (firmware version, USB pause/resume, and Vibe Mode).
- **HELP** (question mark on control pages): symptom-based three-step troubleshooting checklists.
- The chosen mode is remembered across reboots, **except NETWORK**: a board that last ran NETWORK boots into the mode used before it (AUDIO on a fresh board).
- **DISPLAY:** shows a guide until a host streams, then displays the host's picture full screen. Touch clicks and drags; the **Boot key** (left of the USB-C port) is the right mouse button. See [DISPLAY](#display).
- **AUDIO:** playback feedback, 24-band live spectrum, host-controlled volume readout, and separate microphone/speaker mute.
- **CAMERA:**
  - **CAM 1** uses the optional camera module in the **left** slot (OV3640 up to 2048×1536 JPEG; SC101IOT up to 1280×720 UYVY encoded by the hardware JPEG engine; 640×480 default). During host capture, compact Preview targets 10 fps and factory motion/color recognition retains a 5 fps budget without stalling USB.
  - **CAM 2 (Sign)** stays 640×480 and offers CLOCK, ON AIR, BRB, and DRAW (undo + confirmed clear). Switching local preview tabs never interrupts either host UVC stream.
  - macOS lists one camera per USB device (`ESP-Mosaico Camera`); Windows and Linux list both (`ESP-Mosaico Sign` and `ESP-Mosaico Camera`). See [camera integration](components/usbd_camera/INTEGRATION.md).
- **INPUT:** TRACKPAD (move, tap click, two-finger right-click, two-finger scroll, hold-and-drag) and KEYS (3×3 macro keypad with 18 selectable actions, drag-to-reorder, persistent Mac/Windows shortcut layouts). Keys and dragging are automatically released on USB loss or mode exit.
- **NETWORK:** compact link/SSID/rate readout with traffic totals; see [NETWORK](#network).
- **STORAGE:** writable USB MSC FAT16 disk backed by `/nand/usb-port/udisk` on retained SPI-NAND (zero-format coexistence with Vibe Mode). Eject on the host before switching modes; re-selecting STORAGE reconnects an ejected disk. See [storage integration](components/usbd_storage/README.md).

---

## DISPLAY

The device receives 480×480 RGB565 frames on the vendor bulk interface (`esp-iot-solution` `usb_extend_screen` protocol, advertised as `esp32s31udisp0_R480x480_Ergb16_Fps30_Bl500000`), sends touch/button packets back on the same interface, and exposes a 5-point HID touchscreen plus UAC2 speaker and microphone.

### macOS: `PORT Display.app` (`tools/port_display/`)

```sh
tools/port_display/build.sh --install   # build-mac/PORT Display.app, copied to ~/Applications and opened
tools/port_display/package.sh --out dist --arch native --sign adhoc   # create .dmg + .zip + SHA256SUMS.txt
```

- Adds a 480×480 virtual display (`ESP-Mosaico Display`, declared 127×127 mm / ~96 ppi so WindowServer keeps it online) in System Settings › Displays, streaming up to 30 fps from 60 Hz capture with edge-aware RGB565 spatial dithering and frame deduplication.
- Touch clicks, double-clicks, and drags on the virtual display; the board's **Boot key** sends `'B'` right-click packets alongside `'T'` touch packets.
- Sends a 5 MB frame-boundary resync burst on connect and refreshes touch polling (`'P'`) every second to recover cleanly after USB suspend/reset or Mac sleep/wake.
- `build.sh` creates a private self-signed signing keychain under `~/Library/Application Support/esp-mosaico/port-display-signing/` so local rebuilds retain macOS Screen Recording and Accessibility permissions.
- Built with Command Line Tools (`clang`, macOS 11+ SDK) and static `libusb` (zero Homebrew runtime dependency).
- `tools/port_mirror.py` remains available as a developer test host (`--pattern` test card, or `--at X,Y --size N --touch`).

### Windows 10 / 11: Espressif IDD Driver

Install the Espressif signed IDD driver for `usb_extend_screen` directly from Espressif's official CDN:
[xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe). Plug in the board in DISPLAY mode and Windows adds a 480×480 monitor.

---

## NETWORK

The PC receives a CDC-NCM Ethernet interface carrying the board's Wi-Fi station MAC. Ethernet frames bridge unchanged at L2 between USB and Wi-Fi so the PC obtains its IP directly from the Wi-Fi access point's DHCP server.

- Once the PC sends its first frame, the board releases its own DHCP lease and hands received frames to USB only (**Wi-Fi ESP-Iris is offline while the PC owns the link**). The board reclaims its link when switching modes or 3 s after the PC stops transmitting/unplugs.
- From the PC, send a UDP packet containing `PORT STOP` to port `19773` (`tools/net_check.py stop`) to leave NETWORK and return to the previous mode.
- NETWORK is never restored across reboots.

---

## Wi-Fi

`SETTINGS › Wi-Fi` reuses Vibe Mode's lightweight VUI Wi-Fi renderer and keyboard (`components/usbd_ui/src/usbd_vibe_wifi.c`, backend in `components/usbd_net/usbd_net.c`; see [integration details](components/usbd_ui/VIBE_WIFI.md)):

- Scans 2.4 GHz networks (up to 24 unique SSIDs, strongest first, joined network pinned on top).
- Chosen credentials are stored in the device's `"port"` NVS namespace (`wifi_ssid`, `wifi_pass`); Vibe Mode's shared Wi-Fi credentials are read-only fallback and never overwritten.
- `FORGET` disconnects and clears the app's stored network without falling back to Vibe Mode until a new network is chosen.

---

## ESP-Iris Control Profiles (UART & Optional Wi-Fi TCP)

Because USB Device owns the board's High-Speed USB OTG port, ESP-Iris USB/USJ transports are disabled at runtime:

- **Default (`uart`)**: UART0 at 115200 baud (`sdkconfig.iris.uart.defaults`).
- **Optional (`tcp`)**: Wi-Fi TCP on port `19772` announcing `_esp-iris._tcp` over mDNS (`PORT_IRIS_CONTROL=tcp tools/build.sh`). Note that TCP mode has no pairing authentication on the LAN; see [control profiles](docs/iris-control.md).
- Firmware installation goes through Vibe Mode over USB (`mosaico.py iris system-update` or `tools/install.sh`).

---

## Build and Install

### Prerequisites

- **ESP-IDF** at the pinned commit `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe` (`~/.espressif/esp-idf-pinned-7b9`) with the BSP DVP stability patch applied (`tools/patches/` / `esp-mosaico-bsp`).
- **`ESP_MOSAICO_VIBE`** pointing at a read-only checkout of [esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) (default `../../src/esp-mosaico-vibe`).
- Keep the committed `dependencies.lock` and `tools/factory-camera-dependencies.json`.

### Build Commands

```sh
tools/build.sh                         # build/ with UART0 Iris control (115200); prints ELF SHA-256
PORT_IRIS_CONTROL=tcp tools/build.sh   # optional Wi-Fi TCP Iris control for LAN tools / install.sh
tools/install.sh DEVICE_ID tcp:BOARD_IP:19772 USB_LOCATION
```

See [control profiles](docs/iris-control.md), [DWC2 ISO scope](docs/dwc2-iso.md), and [USB lifecycle](docs/usb-lifecycle.md) for architecture and build details. Version numbers live in both `CMakeLists.txt` and `sdkconfig.defaults` (`CONFIG_APP_PROJECT_VER`).

---

## Host Test Tools

| Tool | Purpose |
|---|---|
| `tools/build_host.sh` + `tools/sim_walk.py` | Zero-hardware native UI simulator (476 checks / 154 bilingual frames in `build-test/essential-firmware/walk/`) |
| `components/usbx/tests/test.sh` | USB stack descriptor, commit, payload, loan, and lifecycle tests under ASan/UBSan |
| `tools/test_camera.py` | 18 native camera capture, RCC, preview, vision, and IMU host test suites |
| `components/usbd_storage/tests/test_*.py` | 5 native SPI-NAND image, blockdev, allocator, metadata ECC, and slice suites |
| `tools/port_display/test.sh` | Native macOS `PORT Display` lifecycle & RGB565 dithering quality tests |
| `tools/tests/` | Unit tests for firmware identity, mirror transfer, Skill export DAG, and repo hygiene |
| `tools/audio_loop.py` + `tools/macaudio.swift` | Live CoreAudio 48 kHz USB audio loopback test |
| `tools/device_regression.sh`, `tools/display_live.py`, `tools/net_check.py`, `tools/audit.py`, `tools/board.py` | Live board regression and diagnostic utilities |

## Verification

Run all offline host regression suites before hardware validation:

```sh
bash tools/build_host.sh && python3.13 tools/sim_walk.py
bash components/usbx/tests/test.sh
python3 tools/test_camera.py
python3 components/usbd_storage/tests/test_image.py && python3 components/usbd_storage/tests/test_blockdev.py && python3 components/usbd_storage/tests/test_allocator.py && python3 components/usbd_storage/tests/test_metadata.py && python3 components/usbd_storage/tests/test_slice.py
bash tools/port_display/test.sh
PYTHONPATH=tools python3.13 -m unittest discover -s tools/tests -v
```

Windows/Linux host compatibility, physical Boot-key handling, and Mac sleep/wake require separate hardware validation. Bluetooth HCI is not implemented.

---

## License & Font Attributions

- **Source code**: [Apache License 2.0](LICENSE)
- **Third-party notices (`libusb` LGPL-2.1-or-later, TinyUSB/DWC2 MIT, SIL OFL 1.1 fonts)**: [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)
- **Bundled fonts (SIL Open Font License 1.1)**: see [`ui/fonts/README.md`](ui/fonts/README.md) ([Inter](https://github.com/rsms/inter), [Archivo](https://github.com/Omnibus-Type/Archivo), [Doto](https://github.com/oliverlalan/Doto), [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC))
