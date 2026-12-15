# 更新日志

## 0.1.0

### 首个公开发布版本

- **6 合 1 运行时免重启切换高速 USB 外设**：集成 DISPLAY（480×480 RGB565 副屏 + HID 触控 + UAC2）、AUDIO（UAC1 48 kHz 声卡 + 24 频段频谱）、CAMERA（双路 UVC 实拍 + 桌面信号牌/画板）、INPUT（多指触控板 + 3×3 宏键盘）、NETWORK（CDC-NCM Wi-Fi 桥接网卡）与 STORAGE（32 MiB 零格式化安全 U 盘）。
- **11 组件无环模块化架构与开源 Agent Skill**：全部核心能力拆分为 `usbd_*` / `usbx` / `app_display` 独立 ESP-IDF 组件，并附带可跨项目复用的开源 Skill 与导出工具。
- **跨平台投屏配套发布**：GitHub Releases 提供 Apple Silicon + Intel 通用版 `PORT-Display-v1.6-macOS-universal.dmg`/`.zip` 及 `SHA256SUMS.txt`（含 `THIRD_PARTY_LICENSES.md`）；Windows 端直接链接乐鑫官方 CDN 签名版 IDD 驱动。
- **老数据与 Vibe Mode 安全共存**：保留 NVS `"port"` 命名空间与 `/nand/usb-port/udisk` 存储目录向后兼容，严格只读继承 Vibe Mode 偏好并禁用自动格式化。

### 已完成验证（0.1.0）

- **固件与分区表**：ESP32-S31 16 MiB UART / TCP 双 profile 零警告全量构建通过（`bootloader.bin` 19,760 B <= 24 KiB），`usb_device-system-update.irisfw` 通过 `inspect-fw` 分区表与未签名校验（含 `partition-table.bin`、`ota_0.bin` 与 `ui_apps.bin`）。
- **离线全套宿主回归（7/7 + GitHub Actions CI）**：双语 154 帧 UI 模拟器（476/476 断言）、`usbx` 协议栈（211,675 + 434 断言，ASan+UBSan）、`usbd_camera`（18/18 套件）、`usbd_storage`（5/5 套件）、macOS `PORT Display` 原生回归（25/25 生命周期 + 像素质量校验）及 Skill/发布卫生门禁（9/9）全部通过。
- **ESP32-S31 真机端到端验证**：实机通过 `iris system-update` 烧录启动并稳定越过 45 s 健康检查窗口（零回滚），成功保留原有 NVS 配置并高速枚举为 `0x303a:0x82a5`（`ESP-Mosaico Audio`），实测全双工 48 kHz 立体声 USB 音频环回（`pitch_hz = 1000.0`，频偏 `0.0%`，信噪比 `62.4 dB`，`0 glitches`）通过。
