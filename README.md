# ESP-Mosaico USB Device（USB 外设）

![ESP-Mosaico USB Device](website/covers/cover-hero.png)

[中文文档](#中文文档) · [English](#english) · [Mosaico Ideas 用户手册](website/README.md) · [更新日志 / Changelog](website/CHANGELOG.md) · [投屏驱动与 macOS 应用下载（Releases）](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest)

**ESP-Mosaico USB Device**（曾用代号 **PORT**）是一款面向 **ESP-Mosaico（ESP32-S31）** 的开源 **6 合 1 单口高速 USB 外设**，支持在机身屏幕上免重启实时切换 6 种 USB 设备模式，采用 11 组件无环模块化架构并内置跨平台 AI Agent Skill，当前版本 **v0.1.0**（Apache License 2.0）。

> **向后兼容说明**：保留已烧录老设备的运行时 NVS 命名空间 `"port"` 与 SPI-NAND 存储路径 `/nand/usb-port/udisk`，直刷升级零数据丢失。

---

## 中文文档

### 6 大高速 USB 模式（单口运行时热切换，免重启）

![ESP-Mosaico USB Device 6 Modes](website/covers/cover-modes.png)

每个功能分配独立 USB PID（VID `0x303A`），避免 Windows / macOS 驱动绑定冲突。请接入 **USB 2.0 高速（480 Mbps）** 接口或 Hub：

| # | 模式 | 电脑端识别设备 | USB PID | macOS | Windows |
|---|---|---|---|---|---|
| 01 | **DISPLAY** | 480×480 RGB565 副屏（`udisp`）+ 5 点 HID 触控 + UAC2 扬声器/麦克风 | `0x2986` | 菜单栏伴侣应用 `PORT Display.app` | 乐鑫官方签名版 IDD 驱动 |
| 02 | **AUDIO** | UAC1 高速声卡（48 kHz / 16-bit 立体声，APLL 时钟 + 24 频段频谱） | `0x82A5` | 系统免驱 | 系统免驱 |
| 03 | **CAMERA** | 双路 UVC MJPEG 摄像头（实拍主摄 OV3640/SC101IOT + VGA 桌面信号牌/画板） | `0x82A2` | 系统免驱（仅主摄） | 系统免驱（双路均支持） |
| 04 | **INPUT** | HID 多指触控板 + 可自定义 3×3 宏键盘（支持 Mac / Windows 快捷键切换） | `0x82A3` | 系统免驱 | 系统免驱 |
| 05 | **NETWORK** | CDC-NCM 高速 USB 网卡（二层桥接板载 Wi-Fi Station MAC） | `0x82A4` | 系统免驱 | 系统免驱（Win10/11 内置 UsbNcm） |
| 06 | **STORAGE** | USB MSC 可读写 FAT16 U 盘（默认 32 MiB，与 Vibe Mode 零格式化安全共存） | `0x82A6` | 系统免驱 | 系统免驱 |

### 投屏驱动与伴侣应用下载（仅 DISPLAY 模式需要）

其余 5 大模式（AUDIO / CAMERA / INPUT / NETWORK / STORAGE）均走系统内置类驱动，无需安装任何软件：

| 平台 | 所需软件 | 下载与安装 |
|---|---|---|
| **Windows 10 / 11** | 乐鑫签名版 IDD 虚拟显示驱动（`esp-iot-solution` `usb_extend_screen`） | 官方 CDN：[xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) · [GitHub Releases 镜像与 SHA256SUMS](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |
| **macOS 11+（Apple Silicon & Intel）** | **PORT Display.app** 菜单栏伴侣应用（480×480 虚拟副屏 + 触控，无需内核驱动） | [GitHub Releases 通用安装包（`.dmg` / `.zip`）](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) · 或源码本地编译 `tools/port_display/build.sh --install` |
| **Linux** | 暂未提供虚拟副屏宿主 | 测试发图/区域投屏脚本：`tools/port_mirror.py` |

> **macOS 首次启动提示**：拖入 `/Applications` 后若社区自签名包被 Gatekeeper 拦截，在终端执行一次：
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> 并在「系统设置 → 隐私与安全性」授予 **录屏与系统录音**（需要触摸控制 Mac 时一并授予 **辅助功能**）。维护者可通过 [`.github/workflows/release-display-host.yml`](.github/workflows/release-display-host.yml) 自动发布 Universal 通用安装包，或本地运行 `tools/port_display/package.sh` 打包。

### 如何返回 Vibe Mode

运行本应用期间，板载 USB-C 接口由本应用接管，连接电脑不再枚举为 ESP-Iris 设备：
1. **应用内切换**：点击主屏右上角 **设置（Settings）→ 设备详情 → Vibe Mode**。
2. **硬件按键兜底**：关机或复位后，**按住机身 AI 键开机**即可强制进入 Vibe Mode。

### 模块化复用与开源 AI Agent Skill

全部硬件驱动、USB 设备协议栈、安全存储、相机流水线、网络桥接与板级服务已拆分为 **`components/` 下 11 个无环 ESP-IDF 组件**，`main/` 仅保留极薄胶水层（[`main/main.c`](main/main.c) + [`main/usbd_gsp.c`](main/usbd_gsp.c)）。同时内置标准跨 Agent Skill（[`.agents/skills/esp-mosaico-usb-device-kit/`](.agents/skills/esp-mosaico-usb-device-kit/SKILL.md)，含 `.claude/skills/` 软链与依赖导出器 `scripts/export_components.py`）：

```bash
# 一键安装到其他项目的 AI Agent（Antigravity / Codex / Cursor / Claude Code）
npx skills add esp-mosaico/mosaico-idea-usb-device --skill esp-mosaico-usb-device-kit

# 或按需导出最小组件子集（如仅导出 USB 协议栈、安全 U 盘、硬件 JPEG、Wi-Fi 等）
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --list
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --recipe usb-storage --target /path/to/my-app
```

### 快速构建与离线验证

- **编译固件**：`tools/build.sh`（默认 UART0 Iris 控制；需要 Wi-Fi TCP 调试时用 `PORT_IRIS_CONTROL=tcp tools/build.sh`），要求钉死版 ESP-IDF（`7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`）与只读的 `ESP_MOSAICO_VIBE` 框架目录。
- **离线宿主测试**（无需硬件）：`bash tools/build_host.sh && python3.13 tools/sim_walk.py`、`bash components/usbx/tests/test.sh`、`python3 tools/test_camera.py`、`bash tools/port_display/test.sh`、`PYTHONPATH=tools python3.13 -m unittest discover -s tools/tests -v`。

详细技术说明、硬件控制与排障文档见下方英文完整文档与 [Mosaico Ideas 用户手册](website/README.md)。

---

## English

Current release: **v0.1.0** *(formerly codenamed **PORT**; preserves runtime NVS namespace `"port"` and `/nand/usb-port/udisk` compatibility for already-flashed boards)*. STORAGE exposes a writable FAT16 USB drive backed by a separate NAND volume; see [storage integration](components/usbd_storage/README.md). AUDIO uses UAC1 for PC and Mosaico hosts; DISPLAY retains its separate UAC2 interface. Camera teardown releases its RCC reference and coordinates stopped capture generations before reopening.

### Display Mode Drivers & Companion App

Only **DISPLAY** mode (USB PID `0x2986`) requires host software; **AUDIO**, **CAMERA**, **INPUT**, **NETWORK**, and **STORAGE** all use built-in Windows/macOS class drivers.

| Platform | Required Software | Where to Download / Build |
|---|---|---|
| **Windows 10 / 11** | Espressif signed IDD virtual display driver (`esp-iot-solution` `usb_extend_screen`) | Official Espressif CDN: [xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) · Mirror + `SHA256SUMS.txt` on [GitHub Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |
| **macOS 11+ (Apple Silicon & Intel)** | **PORT Display.app** menu-bar companion app (virtual 480×480 display + touch; no kernel extension) | Prebuilt Universal `.dmg`/`.zip` on [GitHub Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) (`PORT-Display-v*-macOS-universal.dmg`), or build locally via `tools/port_display/build.sh --install` |
| **Linux** | No virtual-display host yet | Test card / region mirror script: `tools/port_mirror.py` |

> **macOS first-launch tip**: For community ad-hoc signed Release builds, if Gatekeeper blocks opening `PORT Display.app` after dragging it to `/Applications`, run once:
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> Then allow **Screen & System Audio Recording** (and **Accessibility** for touch control) in System Settings › Privacy & Security. Maintainers can publish Universal signed/notarized releases via [`.github/workflows/release-display-host.yml`](.github/workflows/release-display-host.yml) or package locally with `tools/port_display/package.sh`.

Build with `tools/build.sh` (UART0 control by default); use `PORT_IRIS_CONTROL=tcp` for the Wi-Fi TCP profile.
Reuse its existing build cache. Framework and ESP-IDF sources remain read-only.
See [control profiles](docs/iris-control.md), [DWC2 scope](docs/dwc2-iso.md),
and [camera integration](components/usbd_camera/INTEGRATION.md).

## Reusable Components & AI Agent Skill

All drivers, USB device classes, storage, camera capture, network bridging, and
board services are packaged as **11 acyclic ESP-IDF components** under
`components/`, while `main/` holds only the thin composition root
([`main/main.c`](main/main.c) + [`main/usbd_gsp.c`](main/usbd_gsp.c)).

For AI agents and cross-project reuse, start with the repo-resident open-source
skill in [`.agents/skills/esp-mosaico-usb-device-kit/`](.agents/skills/esp-mosaico-usb-device-kit/SKILL.md)
(also symlinked at `.claude/skills/esp-mosaico-usb-device-kit/`, with a
portable dependency exporter `scripts/export_components.py` and multi-agent
install guide):

| Tier | Component | Responsibility | Public Entry |
|---|---|---|---|
| 0 | [`usbd_types`](components/usbd_types/README.md) | Zero-dependency shared value types (device & host simulator) | `usbd_types.h` |
| 1 | [`usbx`](components/usbx/README.md) | Single-port runtime-switchable HS USB Device stack (6 modes + S31 DWC2/UAC1/UVC patches, `usbx_set_identity`) | `usbx_core.h`, `usbx_*.h` |
| 1 | [`usbd_jpeg`](components/usbd_jpeg/README.md) | Serialized S31 HW JPEG encoder (RGB565 & UYVY) + DMA-aligned PSRAM allocator | `usbd_jpeg.h` |
| 1 | [`usbd_storage`](components/usbd_storage/README.md) | Zero-format 32 MiB FAT16 disk on `/nand` (Vibe Mode safe, configurable dir/size, Dhara GC & ECC cache) | `usbd_storage.h` |
| 1 | [`usbd_camera`](components/usbd_camera/README.md) | DVP OV3640/SC101IOT capture helpers, PSRAM-wrapped software JPEG preview, vision & BMI270 IMU | `factory_*.h`, `usbd_camera_*.h` |
| 1 | [`app_display`](components/app_display/README.md) | CO5300 480×480 QSPI OLED + touch + GSP presenter adapter | `app_display.h` |
| 1 | [`usbd_board`](components/usbd_board/README.md) | AI/Boot keys, haptic motor, brightness, Vibe Mode defaults, wear-checked NVS u8/blob helpers | `usbd_board.h` |
| 1 | [`usbd_net`](components/usbd_net/README.md) | Non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS/SNTP (+ optional `usbx` CDC-NCM L2 bridge) | `usbd_net.h` |
| 1 | [`usbd_screen`](components/usbd_screen/README.md) | Callback-driven HW-JPEG ESP-Iris screenshot backend (zero UI/GSP/camera coupling) | `usbd_screen.h` |
| 2 | `usbd_ui` | Pure-C 480×480 RGB565 UI + vendored VUI Wi-Fi renderer + zero-hardware host simulator | `usbd_ui.h` |
| 2 | [`usbd_cam`](components/usbd_cam/README.md) | Dual-stream UVC camera service (CAM 1 sensor + CAM 2 Sign), single capture owner & async preview | `usbd_cam.h` |

ESP-Mosaico Idea for the ESP32-S31 that turns the board into a USB device for a PC. The single USB-C port carries one
function at a time, chosen on the board's HOME screen and switched at run time without a reboot:

| # | Mode | What the PC sees | USB PID | macOS | Windows |
|---|---|---|---|---|---|
| 01 | DISPLAY | vendor "udisp" display (RGB565), HID 5-point touch, UAC2 speaker + mic | 0x2986 | PORT Display app (`tools/port_display`) adds a 480×480 display | Espressif IDD driver (see [DISPLAY](#display)) |
| 02 | AUDIO | UAC1 sound card, 48 kHz / 16-bit, stereo playback and capture over USB (board speaker is mono) | 0x82A5 | built-in driver | built-in driver |
| 03 | CAMERA | native-resolution UVC Camera plus VGA Sign; MJPEG | 0x82A2 | built-in driver, **first camera only** | built-in driver, both cameras |
| 04 | INPUT | HID keyboard, mouse and consumer keys | 0x82A3 | built-in driver | built-in driver |
| 05 | NETWORK | CDC-NCM network card bridged to the board's Wi-Fi | 0x82A4 | built-in driver | built-in UsbNcm driver (recent Windows 10, Windows 11) |
| 06 | STORAGE | USB MSC writable FAT16 drive (default 32 MiB on retained SPI-NAND) | 0x82A6 | built-in driver | built-in driver |

Vendor ID 0x303A. Each function has its own PID, so hosts never reuse another mode's driver binding. The descriptors are
High Speed only: use a USB 2.0 High Speed port or hub.

## Using it

- **HOME** shows the active mode in a large card and the other four modes below it. Open the active card for its
  controls, or choose another mode to switch. Leaving a mode that is streaming asks first; switching blocks repeated taps.
- **Back:** the round button top left, a swipe right from the left edge, or a short press of the **AI key**. On
  the full-screen PC picture in DISPLAY, touches go to the PC, so the AI key returns to the controls. The trackpad's
  touch surface also belongs to the PC; its header retains Back. The USB function keeps running.
- **SETTINGS** (gear on HOME): [Wi-Fi](#wi-fi), language (English / 简体中文; initially follows Vibe Mode), brightness,
  symptom-based help and device details. Device details holds the firmware version, USB pause/resume and Vibe Mode.
- **HELP** (question mark on control pages): choose a symptom and follow three short checks. Related controls retain
  the guide's return path; only the user marks an issue solved.
- The chosen mode is remembered and restored at boot, **except NETWORK** (see below): a board that last ran NETWORK
  boots into the mode used before it (AUDIO on a fresh board).
- **DISPLAY:** the board shows a guide until a host streams, then the host's picture full screen. Touch clicks and
  drags; the **Boot key** (left of the USB-C port) is the right mouse button. See [DISPLAY](#display).
- **AUDIO:** playback feedback, host-controlled read-only volume, and separate microphone/speaker mute. Sample rate
  and format are in details.
- **CAMERA:**
  - CAM 1 is the camera board in the **left** slot. Its detected format table determines the maximum native
    output: OV3640 is 2048×1536 JPEG; SC101IOT is 1280×720 UYVY encoded by the hardware JPEG engine. VGA
    640×480 is the default output, using the verified 25 fps SC101IOT sensor timing. Full resolution remains selectable
    in the host application. During host capture, compact Preview targets 10 fps; full factory recognition
    retains its 5 fps budget. USB never waits for the preview worker. The device picture covers the entire
    rounded window at its original aspect ratio, with the excess centered and cropped.
    Missing-module cards always match the negotiated geometry.
  - The native-resolution stream retains the full sensor field of view. SC101IOT VGA uses the factory centered
    sensor crop; the local display applies its own crop, rotation and optional mirror.
    Motion and red/green/blue recognition use the unchanged factory algorithms and overlay only the local preview.
    These options, local mirror and light are inside More; the main preview stays large and quiet.
    Camera opens in Preview only. Motion/color detection starts only after an explicit choice in More.
  - The bottom Camera / Sign tabs choose the local preview. Sign stays 640×480 and offers CLOCK, ON AIR, BRB and
    DRAW; drawing has undo and confirmed clear. Preview choice does not interrupt either host camera stream.
  - macOS lists one camera per device (AVFoundation gives both functions the same ID, made from the USB location,
    VID and PID) and keeps the device's last function. CAM 1 is that function, so a Mac shows **ESP-Mosaico Camera**.
    Windows and Linux list both, **ESP-Mosaico Sign** first. Other computer-facing function names also start with
    ESP-Mosaico; the installed macOS utility keeps its application name PORT Display.
  - Source frames, JPEG/decoder/analysis buffers and local previews use PSRAM. Failed frame return or sensor
    teardown retains ownership for retry; USB callbacks never directly return a driver frame. SC101IOT raw/JPEG
    banks reserve about 4.5 MiB while the module is fitted, including other USB modes; active DMA and frame loans
    still stop on mode exit or USB pause. This prevents background allocations from fragmenting native HD storage. Capability probing
    happens while detached, including module changes on Home. See [camera integration](components/usbd_camera/INTEGRATION.md).
- **INPUT:** TRACKPAD (move; tap clicks; two-finger tap right-clicks; two-finger scroll; hold and drag) and KEYS (a 3×3
  macro pad). Edit keys to choose nine of 18 actions and drag to reorder; selecting an action already present swaps
  the slots. Save applies the draft, Back offers to discard changes, and editing sends no HID keys. Mac / Windows,
  the last input tab, selected actions and order are remembered. Keys and dragging are released on USB loss or exit.
- **NETWORK:** compact link/SSID/rate feedback, with traffic totals and link information in details; see [NETWORK](#network).
- **STORAGE:** writable USB MSC FAT16 disk backed by `/nand/usb-port/udisk` on the retained SPI-NAND (zero-format coexistence with Vibe Mode). Eject on the host before switching modes; re-selecting STORAGE reconnects an ejected disk. See [storage integration](components/usbd_storage/README.md).

## DISPLAY

The board takes full-screen 480×480 RGB565 frames on the vendor interface (protocol of esp-iot-solution
`usb_extend_screen`, advertised as `esp32s31udisp0_R480x480_Ergb16_Fps30_Bl500000`), sends touches back on the same
interface, and is also a 5-point HID touch screen, a speaker and a microphone.

**macOS: PORT Display** (`tools/port_display`, a menu-bar app)

```sh
tools/port_display/build.sh --install   # build-mac/PORT Display.app, copied to ~/Applications and opened
```

- With PORT in DISPLAY, the app adds a display named "ESP-Mosaico Display" (480×480) that System Settings › Displays lists like a
  monitor: arrange it, mirror the main display onto it, or drag windows to it. The board shows that display at up to
  30 fps; the Mac captures at 60 Hz and selects the newest frame for each USB deadline to reduce input latency.
  Frames whose content did not change are not sent, and the current picture is sent again once a second.
  Touch reports run during video traffic and replace queued interior moves while retaining press/release edges.
- PORT Display 1.6 retains the menu text, icons, full 480×480 image and touch coordinates. An opaque black menu
  backdrop and text antialiasing are rematted over a continuous desktop background; other screen regions are unchanged.
- RGB565 conversion uses edge-aware spatial dithering and sRGB capture: smooth gradients retain dithering,
  while text and thin edges use nearest565 colors without blur or rescaling. Exact565 colors,
  black and white remain unchanged; still images use the same pattern on every frame.
- Touch on the board clicks, double-clicks and drags on the PORT display (menu: 用 PORT 触摸控制 Mac). The panel has
  about 12 pixels per mm, so a finger that moves less than 4 px (about 0.3 mm) taps where it went down, and a second
  tap within 80 px (about 6.5 mm) and the double-click interval double-clicks at the first tap's point. The 4 px for
  that second tap count from where the finger landed, not from the point it was moved to.
- The board's **Boot key** is the right mouse button while the PC picture is up (the board sends 'B' packets next to
  the 'T' touch packets). The press lands at the cursor if it is on the PORT display, else where the last touch lifted,
  so tap an item and then press Boot. The release always follows, even if the picture went away in between. Only
  PORT Display 1.2 and later read 'B' packets; the HID touchscreen (Windows) has no right button, where press and
  hold is the right click.
- The board stops sending touches when its USB bus is suspended or reset (`usbx_display_reset`), and the app's link
  can outlive that. The app therefore repeats the touch request (END header with cmd 'P') every second.
- The board's frame parser has no resync: a host that stops mid-frame (app killed, crash) leaves it reading pixels as
  headers, and no picture lands again while touch keeps working. Every time the app opens the link it first sends
  about 5 MB that puts the parser back on a frame boundary (`resync` in `PortDisplay.m`, about 0.4 s).
- Unplugging PORT or choosing another mode removes the display; it comes back by itself with DISPLAY.
- PORT Display 1.3 releases held mouse buttons when disconnected, touch control is disabled, the virtual display
  ends, the Mac sleeps, or the app quits. After wake it opens a fresh USB session and resynchronizes the frame parser.
- Permissions, asked the first time (Privacy & Security): **Screen & System Audio Recording** to capture the PORT
  display (until then the board shows a card asking for it), **Accessibility** for touch.
- macOS ties those permissions to the signing certificate. `build.sh` signs with a self-signed certificate it makes on
  first use, kept in a keychain of its own under `~/Library/Application Support/esp-mosaico/port-display-signing/`
  (the login keychain is not touched), so rebuilds keep the permissions. Deleting that folder means allowing the app
  again; `tccutil reset ScreenCapture com.espressif.mosaico.port-display` (and `Accessibility`) clears old entries.
- The app opens at login once it was started from an Applications folder (menu: 登录时自动打开; a LaunchAgent at
  `~/Library/LaunchAgents/com.espressif.mosaico.port-display.plist`).
- Built with the Command Line Tools (clang, macOS 11 SDK) and Homebrew's static libusb; runs on macOS 11 and later.
- It relies on two Apple APIs: CGVirtualDisplay (private, the one DeskPad and BetterDisplay use) and CGDisplayStream
  (deprecated since macOS 15; macOS may ask again for screen recording now and then). A macOS update can break either.
- WindowServer keeps a virtual display offline when its declared size gives a density far above a desktop monitor's.
  The app therefore declares 127 mm a side (about 96 ppi), not the panel's real 39 mm.
- `tools/port_mirror.py` stays as a test host: `--pattern` (test card, no permissions), or mirror a screen square
  (`--at X,Y --size N`, `--touch`).

**Windows: Espressif IDD driver** for esp-iot-solution `usb_extend_screen` (Windows 10 and 11):
[xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe).
Install it, then plug in PORT in DISPLAY; Windows adds a 480×480 monitor.

Linux: this project has no host for the protocol.

## NETWORK

The PC gets a CDC-NCM network card whose MAC address is the board's Wi-Fi station MAC. Ethernet frames are bridged
unchanged between USB and the Wi-Fi station, so the PC joins the board's Wi-Fi network as itself and gets its address
from that network's DHCP server. The board needs a Wi-Fi network ([Wi-Fi](#wi-fi)); without one the NETWORK page
offers CHOOSE WI-FI, and its network card opens the same Wi-Fi page.

- Because the PC uses the station MAC, the board's own IP stack steps aside once the PC uses the card: on the PC's
  first frame the board releases its DHCP lease and received frames go to USB only. **ESP-Iris over Wi-Fi is offline
  while the PC has the link.** Until then (a PC that never brings the card up, a locked Mac that has not named the new
  interface) the board keeps its own link.
- The board takes its link (and Iris) back when another mode is chosen on the board, or when the PC has been gone
  (unplugged, asleep) for 3 s; the PC takes it again with its next frame.
- From the PC, a UDP datagram with the payload `PORT STOP` to port 19773, sent through the PORT interface
  (`tools/net_check.py stop`), makes the board leave NETWORK and return to the last other mode.
- NETWORK is never restored at boot, so a power cycle always brings Iris back.
- Wi-Fi reconnects re-apply the bridge. While the station is disconnected the PC's link is reported down.
- The board's own address can change across a session: the PC's DHCP lease is for the station MAC, and when the board
  takes its link back it gets whatever the access point now gives that MAC (seen once: 192.168.1.102 became .100).
  Point `--endpoint` at the new address.
- The NETWORK page shows connection state, SSID and one receive/transmit rate row. Tap the rate row for totals;
  tap the network card for Wi-Fi and its connection details.
- TinyUSB's NCM driver has no hook for a finished IN transfer, so `components/usbx/usbx_net.c` wraps the class driver:
  frames waiting for the PC go into a transfer block as soon as one frees, and a PC frame the Wi-Fi driver had no
  buffer for is offered again when Wi-Fi reports one sent.
- On macOS, the first time the card appears it becomes a new network service. Check
  `networksetup -listnetworkserviceorder` and keep it below your usual connection if you don't want the Mac to route
  everything through it (changing the order needs an administrator). Placed above Wi-Fi, PORT becomes the Mac's
  default route whenever no wired connection ranks higher.

## Wi-Fi

SETTINGS › Wi-Fi (or the network card on the NETWORK page) picks the board's network on the board itself, with the
original renderer, resource bundle, list and keyboard from Vibe Mode (adapter in
`components/usbd_ui/src/usbd_vibe_wifi.c`, backend in `components/usbd_net/usbd_net.c`; see
[integration details](components/usbd_ui/VIBE_WIFI.md)):

- Opening the page scans; the icon top right scans again. The list holds up to 24 networks, one row per name (the
  strongest), strongest first, with the joined one pinned on top. Drag or flick to scroll. Only 2.4 GHz networks are
  listed (the ESP32-S31 radio has no 5 GHz).
- An open network joins at once. A secured one opens the password page: a field with a show/hide eye and a keyboard
  with four layers (lower, upper, `123`, `#+=`; every printable ASCII character), a preview bubble over the pressed
  key, and a press that slides off its key types nothing. GO requires 8–63 bytes or a 64-digit hexadecimal key.
- Joined returns to NETWORK if configuration began there; other callers retain the network list. A wrong password
  (reported by the access point within a few seconds) stays on the
  page with the text kept; a network that has not answered after 20 s is "not in range". After a failure the board goes back to the
  network it had.
- Back cancels the pending request, clears the password projection and restores the saved connection. Worker
  requests and results carry an epoch so an older queued begin/result cannot override cancellation or a newer choice.
- Tap the whole current-network card for details, saved-network reconnect and confirmed Forget; the original small
  inline Forget control is hidden through VUI's public bindings.
- The chosen network is saved in PORT's own NVS namespace `port` (`wifi_ssid`, `wifi_pass`) and used at every boot.
  Vibe Mode's saved network is only read, never written: PORT falls back to it while nothing was chosen on PORT, and
  Vibe Mode keeps using its own.
- FORGET removes PORT's choice and disconnects. The board then stays offline (it does not fall back to Vibe Mode's
  network) until a network is picked, so **Iris is offline after FORGET**; pick a network on the board or use Vibe Mode.
- Characters outside printable ASCII and a few symbols (· … – —) in a name, such as a Chinese SSID, show as "?";
  Vibe Mode has no glyphs for them either.

## ESP-Iris over Wi-Fi (exception to the USB rule)

ESP-Iris normally owns the board's High Speed USB port. PORT needs that port for its own functions, so it builds ESP-Iris
with the TCP transport (`ESP_IRIS_BUILD_PROFILE=tcp`, `CONFIG_ESP_IRIS_TRANSPORT_USB=n`):

- The board joins the network chosen on it ([Wi-Fi](#wi-fi)), else the one saved by Vibe Mode (`wifi_ssid` /
  `wifi_password` in the shared settings), and announces `_esp-iris._tcp` over mDNS on port 19772. The Gateway finds
  it, or takes `--endpoint tcp:IP:19772`. The Mac must be on the same network.
- Logs, device status, screenshots and pointer input all work over Wi-Fi. Screenshots come from PORT's own frames as
  480×480 JPEG (`components/usbd_screen/usbd_screen.c`); `{"width":640,"height":480}` returns CAM 1's live picture instead while it
  streams.
- **Installing** goes through Vibe Mode, which still has USB Iris: `tools/install.sh` asks the running app to enter Vibe
  Mode over Wi-Fi, waits for Vibe Mode on USB, runs `iris system-update` over USB, and checks the running firmware's
  SHA-256 against `build/usb_device.elf` over Wi-Fi.
- **Recovery is unchanged:** hold the AI key at power-on to boot Vibe Mode with USB Iris.
- Iris is offline while NETWORK is active (above), and whenever the board has no Wi-Fi.
- On a crowded channel Iris degrades before the USB functions do: requests time out (HTTP 504 from the Gateway), log
  lines are lost ("ESP-Iris: log buffer overflow"), and the board can stay unreachable for over 10 minutes (a power
  cycle brings it back). Iris accepts one TCP client at a time; "link closed" usually means retry in a few seconds.
- A Gateway that stops without releasing the board leaves its session owning it; the next `iris logs` is refused
  ("not owned by this session"). `iris status --project .` lists it as an orphaned session, and
  `iris reconcile --project . --device-id ID` clears it.

## Build and install

Requirements:

- ESP-IDF at the framework's pinned commit `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`
  (`~/.espressif/esp-idf-pinned-7b9`), with the BSP's DVP patch applied:
  `submodule/esp-mosaico-bsp/components/mosaico_module_camera/patches/esp-idf-dvp-frame-capture-stability.patch`
  (in `src/esp-mosaico-vibe`). Without it, CAM 1 frames can arrive short or shifted.
- `ESP_MOSAICO_VIBE` pointing at the vibe checkout (default `../../src/esp-mosaico-vibe`); the build only reads it.
- Keep the committed `dependencies.lock`. The exact framework, BSP, utils and SDK
  revisions and resolved registry versions are recorded in
  `tools/factory-camera-dependencies.json`. The SDK prerequisite patch is also
  retained in `tools/patches/`; CMake checks its required input hashes before
  generating private build copies.

```sh
tools/build.sh                         # build/ with UART0 Iris control (115200); log in build/build.log, prints the ELF SHA-256
PORT_IRIS_CONTROL=tcp tools/build.sh    # optional Wi-Fi TCP Iris control, needed by install.sh and the LAN tools below
tools/install.sh DEVICE_ID tcp:BOARD_IP:19772 USB_LOCATION
#   e.g. tools/install.sh <DEVICE_ID> tcp:192.168.1.100:19772 1-1.2.2.2
```

The control option applies to both new and retained build directories. A later
plain `tools/build.sh` restores the default UART configuration. The TCP profile has no
pairing: anyone on the LAN can drive the board and, through its UI, the computer it is plugged into. See
[Iris control profiles](docs/iris-control.md) for pins, resolved settings and verification.
Each invocation explicitly reconfigures CMake, clearing previous ENV-only
compiler overrides when they are absent. For a deliberate legacy comparison,
set `EXTRA_CFLAGS='-DUAC1_HS_STREAM_INTERVAL=1 -DPORT_DWC2_IRQ_LEVEL3=0'` for
that invocation. A subsequent plain build restores HS4/IRQ3.

With the board on the Mac's network (pick it on SETTINGS › Wi-Fi) and outside NETWORK, the whole install runs by
itself (about 90 s). Without Wi-Fi to the board, put it in Vibe Mode by hand (SETTINGS › Vibe Mode,
or hold the AI key at power-on) and run
the same command: it writes the firmware over USB, then reports `outcome_unknown` because the SHA-256 check needs
Wi-Fi. The app marks itself healthy 3 s after boot (`CONFIG_ESP_MOSAICO_APP_AUTO_ACCEPT`), so it is not rolled back;
read the version on the board's SETTINGS page.

The version lives in `sdkconfig.defaults` (`CONFIG_APP_PROJECT_VER`) and `CMakeLists.txt`; bump both.
`tools/build_host.sh` builds the host preview library (the device UI core with a fake USB model) that
`tools/port_sim.py` and `tools/sim_walk.py` drive.

## Test tools (macOS host)

| Tool | Use |
|---|---|
| `tools/audit.py` | taps, swipes and screenshots through the project's Gateway; `cam NAME` saves CAM 1's live picture; `usb` / `wait-usb` read what the Mac enumerates |
| `tools/board.py` | one board over an explicit `--endpoint`: `shot NAME`, `tap X Y [NAME]`, `status` (pointer RPC and screenshots; `board.pointer` also sends moves for drags) |
| `tools/sim_walk.py` | native pointer/AI journeys; use `--journey` / `--lang` for a focused run, `--verbose` for individual assertions; see [Verification](#verification) |
| `tools/port_display/` | DISPLAY host for users: the PORT Display menu-bar app (see [DISPLAY](#display)) |
| `tools/port_display/test.sh` | native Mac lifecycle regression, intercepting mouse events and using fake preferences; no USB writes |
| `tools/device_regression.sh --home-ready --device-id ID --endpoint tcp:IP:19772` | fixed hardware regression for one board (`--device-id` or `PORT_DEVICE`) from a shell with LAN access; quit PORT Display and return the board to HOME first; `--no-cam1` when no camera module is fitted |
| `tools/display_live.py --device-id ID --endpoint tcp:IP:19772` | PORT Display with the board: held touches let go on touch-off, quit and the board dropping off USB; the PORT display returning. Drives the app's menu through System Events and reads the Mac with `tools/macstate.m` (built to `build-mac/macstate`) |
| `tools/port_mirror.py` | DISPLAY test host: `--pattern` test card or a screen square |
| `tools/audio_loop.py`, `tools/macaudio.swift` | AUDIO: play to and record from PORT through CoreAudio without changing the Mac's default devices |
| `tools/net_check.py` | NETWORK: PORT's interface and service order, DHCP, download speed (`--lan IP` serves the file from this Mac's wired address, so the access point's internet uplink is not measured), `PORT STOP` |

Board tools write their output (screenshots, logs, `result.json`, installed ELFs) under `build-test/`, which git
ignores. `audit.py` reads the board's USB location (as `system_profiler` numbers the hub ports) from `PORT_USB`,
default `1-1.2.2.2`, and its Device ID for taps and screenshots from `--device-id` or `PORT_DEVICE`.

`iris logs` replays history from a ring buffer first; read only the lines after the newest boot.

## Verification

Run `tools/build_host.sh`, then use a Python with Pillow and numpy for the native UI
journeys. Select affected journeys for a small change; omit selectors for all
journeys in both languages. Detailed checks and frames use the same ignored
`build-test/essential-firmware/walk/` directory; stdout summarizes each journey.

```sh
python3.13 tools/sim_walk.py --journey wifi --journey wifi-dense
python3.13 tools/sim_walk.py --journey input --lang en
python3.13 tools/sim_walk.py --verbose   # all assertions, when needed
```

Retain the native [UVC contract checks](components/usbx/tests/README.md),
[camera checks](components/usbd_camera/README.md#host-verification), and
`tools/port_display/test.sh` for their owning changes.

Run all offline host regression suites before hardware validation:

```sh
bash tools/build_host.sh && python3.13 tools/sim_walk.py
bash components/usbx/tests/test.sh
python3 tools/test_camera.py
python3 components/usbd_storage/tests/test_image.py && python3 components/usbd_storage/tests/test_blockdev.py && python3 components/usbd_storage/tests/test_allocator.py && python3 components/usbd_storage/tests/test_metadata.py && python3 components/usbd_storage/tests/test_slice.py
bash tools/port_display/test.sh
PYTHONPATH=tools python3.13 -m unittest discover -s tools/tests -v
```

Windows/Linux compatibility, physical Boot-key handling and Mac sleep/wake
require separate hardware validation. Bluetooth HCI is not implemented.
