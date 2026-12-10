# ESP-Mosaico USB 外设（6 合 1 高速 USB 桌面工具）

![ESP-Mosaico USB Device Hero](covers/cover-hero.png)

**USB 外设** 将 ESP-Mosaico 变成一台单口、运行时免重启热切换的 **6 合 1 高速 USB 外设**。在机身主屏一键切换 **投屏副屏（DISPLAY）**、**USB 声卡（AUDIO）**、**双路 UVC 摄像头（CAMERA）**、**触控板与宏键盘（INPUT）**、**USB 无线网卡（NETWORK）** 与 **32 MiB 加密隔离 U 盘（STORAGE）**，支持中英双语界面，每个功能使用独立 USB PID（VID `0x303A`），避免宿主机驱动缓存冲突。

> **重要提示：如何返回 Vibe Mode**
>
> 运行本应用期间，板载 USB-C 接口由本应用接管为自定义高速 USB 外设，此时连接电脑不会再枚举为 ESP-Iris 设备，属于正常行为。如需切换或安装其他 IDEA，可通过以下任一方式返回 Vibe Mode：
>
> 1. **应用内切换**：点击主屏右上角 **设置（Settings）→ 设备详情 → Vibe Mode**，设备将自动重启进入 Vibe Mode。
> 2. **硬件按键兜底**：关机或复位后，**按住机身 AI 键开机**即可强制进入 Vibe Mode。

---

## 快速上手与投屏驱动下载

除 **DISPLAY（投屏副屏）** 需要安装电脑端驱动/伴侣软件外，其余 **AUDIO / CAMERA / INPUT / NETWORK / STORAGE** 5 大模式全部走 Windows / macOS 系统内置类驱动，即插即用。

1. 在 Vibe Mode 中安装并启动 **USB 外设**，用支持 **USB 2.0 高速（480 Mbps）** 的 USB-C 数据线连接电脑。
2. 在主屏（HOME）点选想要启用的模式卡片即可热切换，无需重启。
3. 如需使用 **DISPLAY（投屏副屏）**，请先在电脑端安装对应程序：

| 电脑系统 | 所需软件 | 下载地址 |
| --- | --- | --- |
| **Windows 10 / 11** | 乐鑫官方签名版 IDD 虚拟显示驱动（`usb_extend_screen`） | [乐鑫官方 CDN 直链](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) · [GitHub Releases 镜像与校验和](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |
| **macOS 11+（Apple Silicon & Intel）** | **PORT Display.app** 菜单栏伴侣应用（虚拟 480×480 副屏 + 触摸控制，无需内核驱动） | [GitHub Releases 通用安装包（`.dmg` / `.zip`）](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |

> **macOS 首次启动提示**：将 `PORT Display.app` 拖入 `/Applications` 后，若系统 Gatekeeper 提示无法验证开发者，在终端执行一次：
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> 并在「系统设置 → 隐私与安全性」中允许 **录屏与系统录音**（需要触摸反控 Mac 时一并允许 **辅助功能**）。

### 所需硬件

- **ESP-Mosaico** 开发板（ESP32-S31，裸板即可使用全部基础模式）
- 支持 **USB 2.0 High Speed** 的 USB-C 数据线与电脑接口 / Hub
- **可选扩展**：左侧插槽接入 ESP-Mosaico 相机模块（OV3640 / SC101IOT）后，CAMERA 模式自动解锁实拍 UVC 摄像头（未插模块时仍可使用 CAM 2 桌面信号牌 / 手绘白板）

---

## 6 大核心模式一览

![ESP-Mosaico USB Device 6 Modes](covers/cover-modes.png)

- **01 · DISPLAY（投屏副屏 · PID `0x2986`）**：在电脑上新增一块 480×480 RGB565 原生副屏（最高 30 fps、支持边缘感知抖动与去重传输），同时集成 5 点 HID 触控与 UAC2 扬声器/麦克风；全屏画面下点击/拖拽直接控制电脑，**Boot 键**为鼠标右键，短按 **AI 键**返回机身控制页。
- **02 · AUDIO（USB 声卡 · PID `0x82A5`）**：标准免驱 UAC1 高速声卡（48 kHz / 16-bit 立体声，APLL 精准时钟 + 16.16 高速异步反馈），机身实时显示 24 频段频谱，支持独立扬声器/麦克风硬件静音。
- **03 · CAMERA（双路 UVC 摄像头 · PID `0x82A2`）**：同时提供 **CAM 1 实拍摄像头**（OV3640 最高 2048×1536 MJPEG、SC101IOT 最高 1280×720 硬件 JPEG，支持本机移动/颜色识别叠加、镜像与补光）与 **CAM 2 桌面信号牌**（640×480 时钟 / ON AIR / BRB / 触屏手绘白板，Windows / Linux 支持双路同时选择，macOS 默认显示实拍主摄）。
- **04 · INPUT（触控板与宏键盘 · PID `0x82A3`）**：标准免驱 HID 键鼠与媒体控制，含多指手势触控板（单击、双指右键、双指滚轮、长按拖拽）以及可自由编排的 3×3 宏按键面板（18 项预设动作，支持 Mac `⌘` / Windows `Ctrl` 布局切换并持久化）。
- **05 · NETWORK（USB 无线网卡 · PID `0x82A4`）**：免驱 CDC-NCM 高速以太网接口，直接桥接板载 Wi-Fi Station MAC，让无网卡主机或工控机一线接入 Wi-Fi；支持电脑端发送 UDP `PORT STOP`（端口 19773）一键退出网卡模式。
- **06 · STORAGE（安全 U 盘 · PID `0x82A6`）**：基于板载 SPI-NAND 暴露默认 32 MiB 可读写 FAT16 U 盘，严格采用 `format_if_mount_failed=false` 挂载与 `/nand/usb-port/udisk` 目录隔离（含分片存储与 CRC32 掉电日志），与 Vibe Mode 和其他应用数据安全共存，绝不自动格式化。

---

## 操作说明

- **返回上一级**：点击左上角返回键、屏幕左缘右滑，或短按机身 **AI 键**（全屏投屏时 AI 键专门用于切回控制界面）。
- **设置与 Wi-Fi**：主屏右上角齿轮进入设置，支持独立 Wi-Fi 扫描与密码输入（未单独配置时自动只读继承 Vibe Mode 的 Wi-Fi、语言与亮度）、中英切换、亮度调节、按现象排查的内置帮助向导以及 USB 暂停/恢复。
- **安全切换**：正在投屏/推流/挂载 U 盘时切换模式会弹出确认提示；U 盘模式建议先在电脑端安全弹出后再切走。

---

## English Guide

**ESP-Mosaico USB Device** turns ESP-Mosaico (ESP32-S31) into a single-port, runtime-switchable **6-in-1 High-Speed USB peripheral**—switch between modes right on the board's HOME screen with no reboot. Every function has its own USB PID under VID `0x303A` so Windows and macOS never collide on cached driver bindings.

> **Important: Returning to Vibe Mode**
>
> While USB Device runs, the board's USB-C port is owned by the active USB peripheral function and will not enumerate as an ESP-Iris device. To switch or install another IDEA, return to Vibe Mode at any time via:
> 1. **In-app**: Open **Settings → Device Details → Vibe Mode**.
> 2. **Hardware fallback**: Power off or reset, then **hold the AI key while powering on**.

### Quick Start & Display Drivers

Only **DISPLAY** mode (`0x2986`) requires host software; **AUDIO**, **CAMERA**, **INPUT**, **NETWORK**, and **STORAGE** are completely driver-free on Windows and macOS.

1. Install and launch **USB Device** from Vibe Mode, then connect to a **USB 2.0 High Speed (480 Mbps)** port or hub using a data-capable USB-C cable.
2. Tap any mode card on HOME to switch functions live without rebooting.
3. For **DISPLAY** mode, install the host software for your OS:

| Host OS | Required Software | Download |
| --- | --- | --- |
| **Windows 10 / 11** | Espressif signed IDD virtual display driver (`usb_extend_screen`) | [Official Espressif CDN](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) · [GitHub Releases mirror & SHA256SUMS](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |
| **macOS 11+ (Apple Silicon & Intel)** | **PORT Display.app** menu-bar companion app (480×480 virtual display + touch; no kernel extension) | [GitHub Releases Universal `.dmg` / `.zip`](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |

- **macOS Gatekeeper & permissions**: After dragging `PORT Display.app` to `/Applications`, if macOS blocks the community ad-hoc build, run once:
  ```sh
  xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
  ```
  Then enable **Screen & System Audio Recording** (and **Accessibility** for touch control) in System Settings › Privacy & Security.
- **Required hardware**: ESP-Mosaico board (ESP32-S31) + High-Speed USB-C data cable. **Optional**: plug an ESP-Mosaico camera module (OV3640 / SC101IOT) into the left slot to unlock real-sensor CAM 1 streaming (CAM 2 Sign/Draw works without a camera module).

### 6 High-Speed USB Modes

- **01 · DISPLAY (`0x2986`)**: 480×480 RGB565 secondary monitor (up to 30 fps) + 5-point HID touchscreen + UAC2 speaker/mic. Tap/drag controls the PC; **Boot key** acts as right mouse button; short-press **AI key** returns to controls.
- **02 · AUDIO (`0x82A5`)**: Driver-free UAC1 High-Speed 48 kHz / 16-bit audio interface with APLL clocking, 16.16 HS feedback, 24-band live spectrum, and independent speaker/mic hardware mute.
- **03 · CAMERA (`0x82A2`)**: Driver-free dual UVC MJPEG streams—real sensor camera (OV3640 up to 2048×1536, SC101IOT up to 1280×720 HW JPEG, optional motion/color overlay & light) plus VGA Sign/Draw canvas (`CLOCK` / `ON AIR` / `BRB` / `DRAW`; both cameras appear on Windows/Linux, primary sensor on macOS).
- **04 · INPUT (`0x82A3`)**: Driver-free HID multi-gesture trackpad (tap, two-finger right-click/scroll, hold-drag) + customizable 3×3 macro keypad (18 actions, persistent Mac `⌘` / Windows `Ctrl` layouts).
- **05 · NETWORK (`0x82A4`)**: Driver-free CDC-NCM USB Ethernet bridge backed by the board's Wi-Fi station MAC; send UDP `PORT STOP` to port `19773` to exit NETWORK remotely.
- **06 · STORAGE (`0x82A6`)**: Driver-free writable 32 MiB FAT16 USB drive backed by `/nand/usb-port/udisk` (`format_if_mount_failed=false`, sharded image + CRC32 overlay log) with safe zero-format coexistence alongside Vibe Mode.

### Source Code, Licenses & Font Attributions

- **Open-source repository & reusable 11-component kit**: [esp-mosaico/mosaico-idea-usb-device](https://github.com/esp-mosaico/mosaico-idea-usb-device) ([Apache License 2.0](https://github.com/esp-mosaico/mosaico-idea-usb-device/blob/main/LICENSE))
- **Bundled fonts (SIL Open Font License 1.1)**: [Inter](https://github.com/rsms/inter), [Archivo](https://github.com/Omnibus-Type/Archivo), [Doto](https://github.com/oliverlalan/Doto) (Black), and [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC) (subset)

---

## 开源许可与字体致谢

- **开源代码仓库与 11 组件复用套件**：[esp-mosaico/mosaico-idea-usb-device](https://github.com/esp-mosaico/mosaico-idea-usb-device)（[Apache License 2.0](https://github.com/esp-mosaico/mosaico-idea-usb-device/blob/main/LICENSE)）
- **内置字体许可（SIL Open Font License 1.1）**：
  - [Inter](https://github.com/rsms/inter) & [Archivo](https://github.com/Omnibus-Type/Archivo)
  - [Doto](https://github.com/oliverlalan/Doto)（Black）
  - [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC)（子集）
