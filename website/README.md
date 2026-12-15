# ESP-Mosaico USB 外设

![ESP-Mosaico USB 外设总览](covers/cover-hero.png)

出门忘带 U 盘、临时开会缺摄像头、台式机或工控机没有 Wi-Fi、桌面想加一块顺手的小副屏或快捷键面板？只需一根 USB-C 数据线，**ESP-Mosaico USB 外设** 就能把你的 ESP-Mosaico 变成一台 **6 合 1 高速 USB 桌面外设**——在 `480×480` 触控屏上点一下卡片，就能在 **扩展屏、声卡、双路摄像头、触控板与宏键盘、无线网卡、安全 U 盘** 之间**免重启实时切换**，而且 **6 个模式中有 5 个全程免驱，插上电脑即刻能用**。

> **重要提示：如何返回 Vibe Mode**
>
> 运行本应用期间，板载高速 USB-C 接口由当前选中的 USB 外设功能接管，此时连接电脑不会再识别为 ESP-Iris 设备，属于正常现象。如需切换或安装其他 IDEA，随时可通过以下任一方式返回：
>
> 1. **应用内切换（推荐）**：点击主屏右上角齿轮，进入 **设置 -> 设备详情 -> Vibe Mode**，设备将自动重启进入 Vibe Mode。
> 2. **硬件按键兜底**：断电或复位后，**按住机身 AI 键开机**即可强制进入 Vibe Mode。

---

## 为什么值得装进你的 ESP-Mosaico

1. **一机顶六件，免重启秒切**：不用为了副屏、声卡、宏键盘或 U 盘反复重刷固件，也不用多带一包转接器；在主屏点选卡片即可原地切换，正在投屏、推流或挂载 U 盘时还会弹出二次确认防止误触。
2. **五大模式全程免驱，仅扩展屏需装伴侣**：声卡、双路 UVC 摄像头、键鼠宏键盘、CDC-NCM 无线网卡与 FAT16 U 盘全部走 Windows / macOS 系统内置类驱动，借别人电脑救场也不用折腾安装包。
3. **一功能一独立 PID，绝不串驱动**：在乐鑫 VID `0x303A` 下为 6 种模式分别分配独立 PID，电脑不会因为缓存了上一个模式的驱动而识别异常或需要手动卸载设备。
4. **裸板即用，插上相机更进一步**：无需任何扩展板就能完整体验扩展屏、声卡、键鼠宏键盘、无线网卡、U 盘以及摄像头 2 桌面信号牌/手写白板；左侧扩展槽接入可选相机模块后自动解锁高清实拍主摄与视觉识别。
5. **不碰旧数据，与 Vibe Mode 安全共存**：自动只读继承 Vibe Mode 的语言、亮度与 Wi-Fi 配置（也可在应用内独立覆盖）；U 盘严格隔离在 `/nand/usb-port/udisk` 并禁用自动格式化，绝不会抹掉其他应用或系统资料。

---

## 典型使用场景

- **书桌迷你副屏**：把歌词、聊天窗、番茄钟、终端日志或系统监控拖到 `480×480` 独立方屏上，伸手就能点按拖拽，**Boot 键**还能当右键用。
- **线上会议与直播救场**：装上相机模块立刻当 USB 摄像头；就算没带相机模块，也能切到信号牌亮出 **ON AIR** 直播牌、暂离牌、桌面时钟，或直接手写画图作为第二路视频输入（Windows / Linux 支持双路同时选择）。
- **单手效率快捷键面板**：把复制、粘贴、撤销、截图、锁屏、音量、静音、播放摆成顺手的 `3×3` 宏键盘，支持拖拽换位并一键切换 Mac 与 Windows 快捷键组合；临时缺鼠标时切到同页的多指触控板就能应急操控。
- **无网卡主机一线救网**：台式机、迷你主机、测试机或工控机连不上 Wi-Fi 时，切到无线网卡模式通过 USB 线直接共享板载 Wi-Fi，主机直接从路由器获取 IP。
- **常驻桌面声卡与 24 频段频谱仪**：接上电脑即可作为 48 kHz 高速 UAC1 声卡收发音频，屏幕实时跳动 24 频段频谱，麦克风与扬声器一键独立硬件静音。
- **随身应急 U 盘与双机搭档**：把常用脚本、文档或音频放进 32 MiB 隔离 FAT16 U 盘随身携带；如果手头有两台 ESP-Mosaico，另一台刷上 **USB 主机** 还能直接读取并交互。

---

## 六大模式一眼看懂

![ESP-Mosaico USB 外设六大模式](covers/cover-modes.png)

| # | 模式 | 电脑端识别设备 | USB PID | 是否需要驱动 | 裸板可用 |
| --- | --- | --- | --- | --- | --- |
| 01 | **扩展屏** | `480×480` RGB565 副屏 + 5 点 HID 触控 + UAC2 音频 | `0x2986` | Windows 官方驱动 / macOS 伴侣应用 | 是 |
| 02 | **声卡** | UAC1 48 kHz / 16-bit 高速声卡 | `0x82A5` | 系统免驱 | 是 |
| 03 | **摄像头** | 双路 UVC MJPEG 摄像头（实拍主摄 + 信号牌/手写） | `0x82A2` | 系统免驱 | 信号牌/手写免模块 |
| 04 | **键鼠** | HID 多指触控板、键盘、媒体键与 `3×3` 宏键盘 | `0x82A3` | 系统免驱 | 是 |
| 05 | **网卡** | CDC-NCM 高速 USB 以太网卡（桥接 Wi-Fi） | `0x82A4` | 系统免驱 | 是 |
| 06 | **U 盘** | USB MSC 可读写 FAT16 U 盘（默认 32 MiB） | `0x82A6` | 系统免驱 | 是 |

---

## 分场景功能详解

### 1. 视听桌面：扩展副屏与桌面声卡

![扩展副屏与桌面声卡](covers/cover-display-audio.png)

- **扩展屏（PID `0x2986`）**：为电脑新增一块 `480×480` RGB565 原生副屏，最高 30 fps 传输，内置边缘感知 RGB565 空间抖动与静止帧去重，文字与界面边缘更清晰；同时复合 5 点 HID 触控与 UAC2 扬声器/麦克风。未开伴侣程序前会显示引导与连接说明；进入全屏画面后，点击/拖拽直接控制电脑，**Boot 键**为鼠标右键，短按 **AI 键**随时退回机身控制页。
- **声卡（PID `0x82A5`）**：标准免驱 UAC1 高速声卡（48 kHz / 16-bit，USB 端立体声收发，板载扬声器为单声道），采用 APLL 精准时钟与 16.16 高速异步反馈减少爆音与漂移。机身实时显示电脑同步音量与 24 频段动态频谱，下方大按钮支持麦克风与扬声器独立静音。

### 2. 会议与效率：双路摄像头与键鼠宏键盘

![双路摄像头与宏键盘](covers/cover-camera-input.png)

- **摄像头（PID `0x82A2`）**：支持双路 UVC MJPEG 视频流，切换本机预览页签不会打断电脑端推流。
  - **实拍主摄（CAM 1）**：左侧插槽接入可选 ESP-Mosaico 相机模块即可启用（OV3640 最高 `2048×1536` MJPEG，SC101IOT 最高 `1280×720` 硬件 JPEG，默认 `640×480`），支持移动/颜色目标识别叠加、画面镜像与补光；电脑端选择 `ESP-Mosaico Camera`。
  - **桌面信号牌（CAM 2）**：无需相机模块也能使用，固定 `640×480` 输出，内置 **时钟、直播牌（ON AIR）、暂离牌、手写** 四种模式（手写支持撤销与确认清空）；Windows / Linux 同时列出 `ESP-Mosaico Sign` 与 `ESP-Mosaico Camera`，macOS 因系统限制默认仅显示实拍主摄。
- **键鼠（PID `0x82A3`）**：标准免驱 HID 输入设备，分为 **触控板** 与 **快捷键** 两页，USB 断开或切换模式时自动释放所有按键与拖拽状态，绝不卡键。
  - **触控板**：支持单指移动、轻点单击、双指轻点右键、双指滑动滚动、长按拖拽，并配备独立左右实体感软键。
  - **`3×3` 宏键盘**：默认排布复制、粘贴、撤销、音量减、音量加、静音、播放、截图、锁屏；支持从 **18 项预设动作** 中自由替换与拖拽重排（办公 9 项：复制、粘贴、剪切、撤销、重做、全选、保存、查找、切换应用；媒体 4 项：音量减、音量加、静音、播放；系统 5 项：截图、锁屏、回车、Esc、退格），并支持一键切换并持久保存 Mac 与 Windows 布局。

### 3. 随身救场：无线网卡、安全 U 盘与内置排查

![无线网卡、U 盘与自检](covers/cover-net-storage.png)

- **无线网卡（PID `0x82A4`）**：免驱 CDC-NCM 高速以太网接口，复用板载 Wi-Fi Station MAC 进行二层帧透传，电脑直接由路由器 DHCP 分配 IP，适合给无网卡主机临时联网。电脑端向端口 `19773` 发送 UDP 口令 `PORT STOP` 即可远程退出网卡模式；且网卡模式不会在重启后自动恢复，避免意外断掉常规使用。
- **安全隔离 U 盘（PID `0x82A6`）**：基于板载 SPI-NAND 挂载 `/nand/usb-port/udisk`，默认新建容量为 **32 MiB** 的可读写 FAT16 U 盘（编译期可配置 4 至 96 MiB，已有磁盘保留原容量）。严格采用 `format_if_mount_failed=false` 挂载、64 KiB 分片与 CRC32 掉电日志，与 Vibe Mode 及其他应用数据隔离共存；切换模式或拔线前建议先在电脑端安全弹出。
- **设置与内置三步排查**：右上角齿轮进入设置，支持 2.4 GHz Wi-Fi 扫描与密码输入（复用 Vibe Mode VUI 键盘，最多列出 24 个不重复网络）、中英双语切换、亮度调节、USB 暂停/恢复；每个控制页右上角 `?` 均内置按现象分步的三步排查向导，不识别时直接照屏自检。

---

## 30 秒快速上手与投屏伴侣下载

### 所需硬件

- **ESP-Mosaico** 开发板（ESP32-S31，裸板即可使用 5 大完整模式及摄像头信号牌）
- 支持 **USB 2.0 高速（480 Mbps）** 的 USB-C 数据线与电脑接口 / Hub（描述符仅声明高速模式，请勿使用纯充电线）
- **可选扩展**：左侧扩展槽接入 ESP-Mosaico 相机模块（OV3640 / SC101IOT）解锁 CAM 1 实拍主摄

### 安装与使用步骤

1. 在 Vibe Mode 中安装并启动 **USB 外设**，用高速 USB-C 数据线连接电脑。
2. 在主屏点选想要启用的模式卡片即可免重启切换；声卡、摄像头、键鼠、网卡、U 盘 5 个模式无需安装任何软件。
3. 如需使用 **扩展屏**，先在电脑端安装对应伴侣/驱动：

| 电脑系统 | 所需软件 | 下载地址 |
| --- | --- | --- |
| **Windows 10 / 11** | 乐鑫官方签名版 IDD 虚拟显示驱动（`usb_extend_screen`） | [乐鑫官方 CDN 直链](https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe) |
| **macOS 11+（Apple Silicon 与 Intel）** | **PORT Display.app** 菜单栏伴侣应用（`480×480` 虚拟副屏 + 触控，无需内核驱动） | [GitHub Releases 通用安装包（`.dmg` / `.zip`）](https://github.com/esp-mosaico/mosaico-idea-usb-device/releases/latest) |
| **Linux** | 暂未提供虚拟副屏宿主 | 可使用仓库内 `tools/port_mirror.py` 进行测试发图或区域投屏 |

> **macOS 首次启动提示**：将 `PORT Display.app` 拖入 `/Applications` 后，若系统 Gatekeeper 提示无法验证开发者（社区自签名包），在终端执行一次：
> ```sh
> xattr -dr com.apple.quarantine "/Applications/PORT Display.app"
> ```
> 并在「系统设置 -> 隐私与安全性」中允许 **录屏与系统录音**（需要触摸反控 Mac 时一并允许 **辅助功能**）。

---

## 按键与交互速查

| 操作方式 | 对应功能 |
| --- | --- |
| 点击主屏大卡片 | 进入当前已启用模式的控制页 |
| 点击主屏底部模式图标 | 免重启切换 USB 模式（推流/挂载中会二次确认） |
| 左上角返回键 / 左缘右滑 / 短按 **AI 键** | 返回上一级（后台 USB 功能保持运行；全屏投屏时短按 AI 键切回控制页） |
| **Boot 键**（USB-C 口左侧） | 扩展屏全屏状态下作为鼠标右键 |
| 右上角齿轮 | 进入设置（Wi-Fi、语言、亮度、帮助、设备详情、USB 暂停/恢复） |
| 控制页右上角 `?` | 打开对应模式的三步症状排查向导 |
| **按住 AI 键开机** | 硬件兜底，强制启动进入 Vibe Mode |

---

## 常见问题

- **装完后电脑连不上 ESP-Iris，还能换回其他应用吗？**
  可以。运行期间 USB-C 口用于提供自定义高速外设，所以不会枚举为 ESP-Iris。在主屏右上角进入 **设置 -> 设备详情 -> Vibe Mode**，或断电后 **按住 AI 键开机** 即可随时返回。
- **没有相机模块能用摄像头模式吗？**
  可以。未插相机模块时，CAM 2 桌面信号牌（时钟、直播牌、暂离牌、手写）以及其余 5 大模式全部可用；接入左侧相机模块后自动解锁 CAM 1 实拍主摄。
- **为什么在 macOS 上只看到一个摄像头？**
  这是 macOS 内置 UVC 驱动的限制：对单个 USB 设备默认仅枚举第一路主摄（`ESP-Mosaico Camera`）。Windows 与 Linux 可同时看到实拍主摄与信号牌两路摄像头。
- **开启 U 盘会清空或格式化我原来的板载数据吗？**
  不会。U 盘镜像隔离存放在 `/nand/usb-port/udisk`，挂载时严格禁用自动格式化（`format_if_mount_failed=false`）。如遇已有旧版数据或老版本固件，NVS 命名空间 `"port"` 与该目录均向后兼容保留。另注：截图中的模拟盘容量为 `64.0 MiB`，实机首次创建默认为 `32 MiB`。
- **开启无线网卡共享后，为什么 Wi-Fi 远程管理会暂停？**
  当电脑发包接管二层桥接链路期间，板子会释放自身 DHCP 并将收到的帧全部转交 USB；切走模式或电脑停止传输/拔线 3 秒后会自动恢复。
- **为什么重启后没有停留在上次选的无线网卡模式？**
  除无线网卡外，其他模式都会跨重启记住；为避免设备重启后长期独占 Wi-Fi 桥接链路，上次为无线网卡时会自动回到它之前使用的模式（全新设备默认进入声卡）。

---

## 版本说明与已完成验证（v0.1.0）

- **固件与分区表**：ESP32-S31 16 MiB UART / TCP 双配置零警告构建通过，未签名 `usb-device-v0.1.0.irisfw` 已通过 `inspect-fw` 分区表与资源分区完整性校验（含 `partition-table.bin`、`ota_0.bin` 与 `ui_apps.bin`）。
- **离线宿主回归与 CI**：双语 154 帧 UI 模拟器（`476/476` 断言）、`usbx` 协议栈（`211,675 + 434` 断言，含 ASan 与 UBSan）、`usbd_camera`（`18/18` 套件）、`usbd_storage`（`5/5` 套件）、macOS `PORT Display` 原生回归及发布卫生门禁全部通过。
- **ESP32-S31 真机验证**：实机通过 `iris system-update` 烧录启动并稳定越过 45 秒健康检查窗口（零回滚），成功保留既有 NVS 配置并高速枚举为 `0x303a:0x82a5`，实测全双工 48 kHz 立体声 USB 音频环回（`1000.0 Hz`、频偏 `0.0%`、信噪比 `62.4 dB`、零卡顿）通过。

---

## 开源与二次开发

本项目以 [Apache License 2.0](https://github.com/esp-mosaico/mosaico-idea-usb-device/blob/main/LICENSE) 全量开源于 [esp-mosaico/mosaico-idea-usb-device](https://github.com/esp-mosaico/mosaico-idea-usb-device)。全部驱动、USB 协议栈、安全 SPI-NAND 存储、相机采集与网络桥接按 ESP-IDF 规范拆分为 **11 个无环独立组件**，并附带可跨项目复用的 AI Agent Skill 与最小依赖导出脚本：

```sh
npx skills add esp-mosaico/mosaico-idea-usb-device --skill esp-mosaico-usb-device-kit
```

### 许可与字体致谢

- **开源代码仓库**：[esp-mosaico/mosaico-idea-usb-device](https://github.com/esp-mosaico/mosaico-idea-usb-device)（[Apache License 2.0](https://github.com/esp-mosaico/mosaico-idea-usb-device/blob/main/LICENSE)）
- **第三方许可声明（含 `libusb` LGPL-2.1-or-later、TinyUSB/DWC2 MIT）**：[THIRD_PARTY_LICENSES.md](https://github.com/esp-mosaico/mosaico-idea-usb-device/blob/main/THIRD_PARTY_LICENSES.md)
- **内置字体许可（SIL OFL 1.1 完整文本随仓库 `ui/fonts/` 分发）**：
  - [Inter](https://github.com/rsms/inter) 与 [Archivo](https://github.com/Omnibus-Type/Archivo)
  - [Doto](https://github.com/oliverlalan/Doto)
  - [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC)（子集）
