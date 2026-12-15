| 支持的芯片 | ESP32-S31 |
| ---------- | --------- |

# ESP-Mosaico USB 外设

* [English Version](./README.md)

![ESP-Mosaico USB 外设](website/covers/cover-hero.png)

**ESP-Mosaico USB 外设**（曾用代号 **PORT**）是一款面向 **ESP-Mosaico（ESP32-S31）** 的开源 **6 合 1 单口高速 USB 外设**。在机身主屏上即可免重启实时切换 6 种 USB 设备模式，采用 11 组件无环模块化 ESP-IDF 架构，并附带可跨项目复用的 AI Agent Skill。

当前版本：**v0.1.0**（[Apache License 2.0](LICENSE) · [更新日志](website/CHANGELOG.md) · [macOS 投屏应用下载](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest)）。

> **如何返回 Vibe Mode**：运行本应用期间，板载高速 USB-C OTG 口由本应用独占，连接电脑不会枚举为 ESP-Iris 设备。可通过 **设置 → 设备详情 → Vibe Mode** 返回，或在关机/复位后 **按住机身 AI 键开机** 强制进入 Vibe Mode。

> **运行时向后兼容**：完整保留旧版设备的 NVS 命名空间 `"port"`、SPI-NAND 镜像路径 `/nand/usb-port/udisk`、UDP 停播口令 `"PORT STOP"`、各模式 USB VID/PID 以及 macOS `PORT Display.app` Bundle ID，已烧录板子直刷升级不丢配置、不丢 U 盘数据、不重置 macOS 隐私权限。

---

## 6 大高速 USB 模式

![ESP-Mosaico USB Device 6 Modes](website/covers/cover-modes.png)

厂商 ID（VID）为 `0x303A`，每个模式分配独立产品 ID（PID），防止 Windows / macOS 复用缓存驱动绑定。描述符仅支持 **USB 2.0 高速（480 Mbps）**，请使用高速 USB-C 数据线与高速接口/Hub。

| # | 模式 | 电脑端识别设备 | USB PID | macOS | Windows |
|---|---|---|---|---|---|
| 01 | **DISPLAY** | `udisp` 480×480 RGB565 副屏 + 5 点 HID 触控 + UAC2 扬声器/麦克风 | `0x2986` | `PORT Display.app`（[Releases](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) / `tools/port_display`） | 乐鑫官方签名版 IDD 驱动（见 [投屏模式说明](#display-投屏副屏)） |
| 02 | **AUDIO** | UAC1 高速声卡（48 kHz / 16-bit 立体声收发，APLL 精准时钟 + 24 频段频谱） | `0x82A5` | 系统免驱 | 系统免驱 |
| 03 | **CAMERA** | 双路 UVC MJPEG 摄像头（OV3640/SC101IOT 实拍主摄 + VGA 桌面信号牌/画板） | `0x82A2` | 系统免驱（**仅实拍主摄**） | 系统免驱（双路均支持） |
| 04 | **INPUT** | HID 多指触控板、键盘、媒体键与可自由编排的 3×3 宏键盘 | `0x82A3` | 系统免驱 | 系统免驱 |
| 05 | **NETWORK** | CDC-NCM 高速 USB 网卡（二层透传桥接板载 Wi-Fi Station） | `0x82A4` | 系统免驱 | 系统免驱（Win10/11 内置 `UsbNcm`） |
| 06 | **STORAGE** | USB MSC 可读写 FAT16 U 盘（默认 32 MiB，与 Vibe Mode 零格式化安全共存） | `0x82A6` | 系统免驱 | 系统免驱 |

---

## 投屏驱动与伴侣应用下载（仅 DISPLAY 模式需要）

其余 5 大模式（AUDIO / CAMERA / INPUT / NETWORK / STORAGE）均走操作系统内置类驱动，即插即用：

| 平台 | 所需软件 | 下载与安装 |
|---|---|---|
| **Windows 10 / 11** | 乐鑫官方签名版 IDD 虚拟显示驱动（`esp-iot-solution` `usb_extend_screen`） | 乐鑫官方 CDN：[xfz1986_usb_graphic_250224_rc_sign.exe](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) |
| **macOS 11+（Apple Silicon & Intel）** | **PORT Display.app** 菜单栏伴侣应用（虚拟 480×480 副屏 + 触控，无需内核扩展） | [GitHub Releases 通用安装包（`.dmg` / `.zip`）](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) · 或本地源码编译 `tools/port_display/build.sh --install` |
| **Linux** | 暂未提供虚拟副屏宿主 | 测试发图/区域投屏脚本：`tools/port_mirror.py` |

> **macOS 首次启动提示**：拖入 `/Applications` 后，如社区自签名包被 Gatekeeper 拦截，在终端执行一次：
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> 并在「系统设置 → 隐私与安全性」中允许 **录屏与系统录音**（需要触摸反控 Mac 时一并允许 **辅助功能**）。维护者可通过 [`.github/workflows/release-display-host.yml`](.github/workflows/release-display-host.yml) 自动发布 Apple Silicon + Intel 通用包，或本地运行 `tools/port_display/package.sh` 打包。

---

## 如何返回 Vibe Mode

运行本应用期间，板载高速 USB-C OTG 口由本应用独占，连接电脑不会枚举为 ESP-Iris 设备：

1. **应用内切换**：主屏右上角进入 **设置 → 设备详情 → Vibe Mode**。
2. **硬件按键兜底**：关机或复位后，**按住机身 AI 键开机**即可强制进入 Vibe Mode（恢复 USB Iris）。

---

## 模块化组件架构与开源 AI Agent Skill

全部驱动、USB 协议栈、安全 SPI-NAND 存储、相机采集、网络桥接与板级服务拆分为 **`components/` 下 11 个无环 ESP-IDF 组件**（均配备独立 `idf_component.yml` 与 `README.md`），`main/` 仅保留极薄的装配入口（[`main/main.c`](main/main.c) + [`main/usbd_gsp.c`](main/usbd_gsp.c)）。

- **组件目录与复用指南**：[`components/README_CN.md`](components/README_CN.md)
- **开源跨 Agent Skill**：[`.agents/skills/esp-mosaico-usb-device-kit/SKILL.md`](.agents/skills/esp-mosaico-usb-device-kit/SKILL.md)（含 `.claude/skills/esp-mosaico-usb-device-kit` 相对软链与最小依赖导出脚本 `scripts/export_components.py`）

```sh
# 一键安装到其他项目或 AI Agent（Antigravity / Codex / Cursor / Claude Code）：
npx skills add esp-mosaico/mosaico-idea-usb-device --skill esp-mosaico-usb-device-kit

# 或按需导出最小组件子集（如仅导出安全 U 盘、硬件 JPEG、USB 协议栈等）：
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --list
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --recipe usb-storage --target /path/to/my-app
```

| 层级 | 组件 | 职责 | 公共头文件 |
|---|---|---|---|
| Tier 0 | [`usbd_types`](components/usbd_types/README.md) | 零依赖共享值类型（固件与宿主模拟器共用） | `usbd_types.h` |
| Tier 1 | [`usbx`](components/usbx/README.md) | 单口运行时热切换高速 USB 设备栈（6 模式 + S31 DWC2/UAC1/UVC 补丁、`usbx_set_identity`） | `usbx_core.h`, `usbx_*.h` |
| Tier 1 | [`usbd_jpeg`](components/usbd_jpeg/README.md) | 串行化 ESP32-S31 硬件 JPEG 编码器（RGB565 & UYVY）+ DMA 对齐 PSRAM 分配器 | `usbd_jpeg.h` |
| Tier 1 | [`usbd_storage`](components/usbd_storage/README.md) | `/nand` 零格式化 32 MiB 安全 FAT16 U 盘（可配路径/容量、Dhara GC 与元数据 ECC 缓存） | `usbd_storage.h` |
| Tier 1 | [`usbd_camera`](components/usbd_camera/README.md) | DVP OV3640/SC101IOT 采集工具、PSRAM 包装软解预览、视觉检测与 BMI270 IMU | `factory_*.h`, `usbd_camera_*.h` |
| Tier 1 | [`app_display`](components/app_display/README.md) | CO5300 480×480 QSPI OLED + 触控 + GSP 显示适配层 | `app_display.h` |
| Tier 1 | [`usbd_board`](components/usbd_board/README.md) | AI/Boot 按键、震动马达、亮度、Vibe Mode 偏好继承、防磨损 NVS 读写 | `usbd_board.h` |
| Tier 1 | [`usbd_net`](components/usbd_net/README.md) | 非阻塞 Wi-Fi STA + Vibe Mode 回退 + mDNS/SNTP（含可选 `usbx` CDC-NCM 桥接） | `usbd_net.h` |
| Tier 1 | [`usbd_screen`](components/usbd_screen/README.md) | 回调解耦的硬件 JPEG ESP-Iris 截图后端（零 UI/GSP/相机耦合） | `usbd_screen.h` |
| Tier 2 | [`usbd_ui`](components/usbd_ui/README.md) | 纯 C 480×480 RGB565 界面 + 内嵌 VUI Wi-Fi 渲染器 + 零硬件宿主模拟器 | `usbd_ui.h` |
| Tier 2 | [`usbd_cam`](components/usbd_cam/README.md) | 双路 UVC 相机服务（CAM 1 实拍 + CAM 2 信号牌）、单一采集 owner 与异步预览 | `usbd_cam.h` |

---

## 各模式使用要点

### DISPLAY 投屏副屏

通过私有 vendor bulk 接口（`esp-iot-solution` `usb_extend_screen`，广播名 `esp32s31udisp0_R480x480_Ergb16_Fps30_Bl500000`）接收 480×480 RGB565 画面并回传触控/按键事件，同时复合 5 点 HID 触控与 UAC2 音频：

- **macOS**：运行 `PORT Display.app`（`tools/port_display/`）后在「系统设置 → 显示器」新增 480×480 副屏（最高 30 fps，边缘感知 RGB565 空间抖动与静止帧去重）；点击/拖拽直控 Mac，**Boot 键**为鼠标右键，短按 **AI 键**退回机身控制页。
- **Windows**：安装乐鑫签名版 IDD 驱动后接入即出现 480×480 副屏（长按实现右键）。

### AUDIO / CAMERA / INPUT / NETWORK / STORAGE

- **AUDIO**：免驱 UAC1 48 kHz / 16-bit 声卡，支持 24 频段实时频谱与扬声器/麦克风独立硬件静音。
- **CAMERA**：左侧可选相机模块（OV3640 最高 2048×1536 MJPEG，SC101IOT 最高 1280×720 硬件 JPEG）作为 CAM 1；无需模块也可使用 CAM 2 桌面信号牌（时钟 / ON AIR / BRB / 触屏画板）。详见 [`components/usbd_camera/INTEGRATION.md`](components/usbd_camera/INTEGRATION.md)。
- **INPUT**：多指手势触控板 + 3×3 自定义宏按键（18 项预设动作、支持拖拽排序与 Mac `⌘` / Windows `Ctrl` 布局持久化），USB 断开或切换模式自动释放所有按键。
- **NETWORK**：CDC-NCM 网卡复用板载 Wi-Fi Station MAC 二层透传；PC 接入发包期间板子释放自身 DHCP（Wi-Fi Iris 离线），断连 3 秒后自动恢复。PC 端向端口 `19773` 发送 UDP `PORT STOP`（`tools/net_check.py stop`）可远程退出网卡模式。
- **STORAGE**：基于板载 SPI-NAND 挂载 `/nand/usb-port/udisk`（严格禁用自动格式化、64 KiB 分片 + CRC32 掉电日志），切换模式前建议先在电脑端安全弹出。详见 [`components/usbd_storage/README.md`](components/usbd_storage/README.md)。
- **Wi-Fi**：`SETTINGS › Wi-Fi` 复用 Vibe Mode VUI 键盘，仅扫描 2.4 GHz；配置保存在应用自己的 `"port"` 命名空间，只读继承 Vibe Mode Wi-Fi 凭据。详见 [`components/usbd_ui/VIBE_WIFI.md`](components/usbd_ui/VIBE_WIFI.md)。

---

## 构建、烧录与离线验证

### 构建环境要求

- **ESP-IDF**：钉死提交 `7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe`（默认 `~/.espressif/esp-idf-pinned-7b9`），需已打上 BSP 的 DVP 稳定补丁（`tools/patches/`）。
- **`ESP_MOSAICO_VIBE`**：指向只读的 [esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe) 仓库（默认 `../../src/esp-mosaico-vibe`）。
- 保留已提交的 `dependencies.lock` 与 `tools/factory-camera-dependencies.json`。

### 常用构建命令

```sh
tools/build.sh                         # 默认 UART0 Iris 控制（115200），输出 build/usb_device.bin 并打印 ELF SHA-256
PORT_IRIS_CONTROL=tcp tools/build.sh   # 可选 Wi-Fi TCP Iris 调试模式（局域网无配对认证，详见 docs/iris-control.md）
tools/install.sh DEVICE_ID tcp:BOARD_IP:19772 USB_LOCATION
```

版本号同时维护在 `CMakeLists.txt` 与 `sdkconfig.defaults`（`CONFIG_APP_PROJECT_VER`）。更多控制配置与底层机制参见 [`docs/iris-control.md`](docs/iris-control.md)、[`docs/dwc2-iso.md`](docs/dwc2-iso.md)、[`docs/usb-lifecycle.md`](docs/usb-lifecycle.md)。

### 全套离线宿主回归（无需硬件）

```sh
bash tools/build_host.sh && python3.13 tools/sim_walk.py
bash components/usbx/tests/test.sh
python3 tools/test_camera.py
python3 components/usbd_storage/tests/test_image.py && python3 components/usbd_storage/tests/test_blockdev.py && python3 components/usbd_storage/tests/test_allocator.py && python3 components/usbd_storage/tests/test_metadata.py && python3 components/usbd_storage/tests/test_slice.py
bash tools/port_display/test.sh
PYTHONPATH=tools python3.13 -m unittest discover -s tools/tests -v
```

---

## 开源许可与字体致谢

- **项目源码**：[Apache License 2.0](LICENSE)
- **第三方许可声明（`libusb` LGPL-2.1-or-later、TinyUSB/DWC2 MIT、SIL OFL 1.1 字体）**：[`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md)
- **内置字体（SIL Open Font License 1.1）**：详见 [`ui/fonts/README.md`](ui/fonts/README.md)（[Inter](https://github.com/rsms/inter)、[Archivo](https://github.com/Omnibus-Type/Archivo)、[Doto](https://github.com/oliverlalan/Doto)、[Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC)）
