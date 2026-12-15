# Changelog

* [中文版](./website/CHANGELOG.md)

## 0.1.0

### Initial Public Release

- **6-in-1 runtime-switchable High-Speed USB peripheral**: Integrates DISPLAY (480×480 RGB565 secondary monitor + 5-point HID touch + UAC2 audio), AUDIO (UAC1 48 kHz sound card + 24-band spectrum), CAMERA (dual UVC sensor camera + Sign/Draw canvas), INPUT (multi-gesture trackpad + 3×3 macro keypad), NETWORK (CDC-NCM Wi-Fi bridge), and STORAGE (32 MiB zero-format isolated FAT16 USB drive).
- **11-component acyclic ESP-IDF architecture & AI Agent Skill**: Hardware drivers, USB classes, storage, camera, networking, and board services live under `components/` (`usbd_*`, `usbx`, `app_display`) with standalone `idf_component.yml` manifests, `extern "C"` public headers, and a reusable cross-agent skill with dependency exporter.
- **Cross-platform display companion**: GitHub Releases distribute the Universal Apple Silicon + Intel `PORT-Display-v1.6-macOS-universal.dmg`/`.zip` with `SHA256SUMS.txt` and `THIRD_PARTY_LICENSES.md`; Windows links directly to Espressif's official CDN signed IDD driver.
- **Safe coexistence with Vibe Mode**: Preserves the `"port"` NVS namespace and `/nand/usb-port/udisk` backing directory for backward compatibility, inherits Vibe Mode preferences read-only, and strictly disables automatic formatting.

### Verification Performed (0.1.0)

- **Firmware & partition table**: Zero-warning ESP32-S31 16 MiB UART / TCP builds (`bootloader.bin` 19,760 B <= 24 KiB); unsigned `usb_device-system-update.irisfw` verified via `inspect-fw` (`partition-table.bin`, `ota_0.bin`, and `ui_apps.bin`).
- **Offline host regression suites (7/7 + GitHub Actions CI)**: Bilingual 154-frame UI simulator (476/476 checks), `usbx` stack (211,675 + 434 assertions under ASan/UBSan), `usbd_camera` (18/18 suites), `usbd_storage` (5/5 suites), native macOS `PORT Display` regression (25/25 lifecycle + pixel quality checks), and Skill/release hygiene gates (9/9).
- **ESP32-S31 hardware end-to-end check**: Installed via `iris system-update`, booted past the 45 s rollback window, retained existing NVS settings, enumerated at High Speed as `0x303a:0x82a5` (`ESP-Mosaico Audio`), and passed full-duplex 48 kHz stereo USB audio loopback (`pitch_hz = 1000.0`, `0.0%` drift, `62.4 dB` SNR, `0 glitches`).
