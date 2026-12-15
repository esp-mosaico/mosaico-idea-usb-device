# Third-Party Licenses & Notices

**ESP-Mosaico USB Device** is licensed under the [Apache License 2.0](LICENSE).
The repository and its companion release binaries incorporate or link against
the following third-party open-source components and fonts:

## 1. `libusb` (LGPL-2.1-or-later) — macOS `PORT Display.app`

- **Component**: `libusb` (`v1.0.30` in GitHub Release builds, or Homebrew `libusb` in local builds)
- **License**: GNU Lesser General Public License v2.1 or later (`LGPL-2.1-or-later`)
- **Upstream source**: https://github.com/libusb/libusb (release archive: https://github.com/libusb/libusb/releases/tag/v1.0.30)
- **LGPL-2.1 Section 6 notice (relinking)**: Prebuilt macOS `PORT Display.app` releases statically link `libusb-1.0.a` for zero-dependency execution. Complete source code for `PORT Display` (`tools/port_display/PortDisplay.m`, `tools/port_display/PortPixels.h`) and its build/packaging scripts (`tools/port_display/build.sh`, `tools/port_display/package.sh`) are published in this repository under Apache-2.0 so any user may rebuild and relink `PORT Display.app` against a modified version of `libusb` using `--libusb-prefix` / `--libusb-lib`.
- **Full license text**: https://www.gnu.org/licenses/old-licenses/lgpl-2.1.txt

## 2. TinyUSB & DWC2 Integration Helpers (MIT)

- **Files**: `components/usbx/tusb/usbx_dwc2_iso.h`, `components/usbx/tusb/usbx_dwc2_iso.inc`, `components/usbx/tusb/usbx_dwc2_lifecycle.inc`, `components/usbx/tests/dwc2_irq_host.c`, `components/usbx/tests/dwc2_iso_host.c`, `components/usbx/tests/dwc2_iso_scope_host.c`
- **License**: MIT License (compatible with Apache-2.0; aligns with upstream [TinyUSB](https://github.com/hathach/tinyusb)).

## 3. Bundled Fonts (SIL Open Font License 1.1)

All bundled font files (including derived subsets and rasterized glyph tables) are licensed under the **SIL Open Font License, Version 1.1** (`OFL-1.1`). Complete license texts are included under `ui/fonts/`:

| Files | Upstream Font | License File |
|---|---|---|
| `ui/fonts/MosaicoDisplay.ttf` | [Archivo](https://github.com/Omnibus-Type/Archivo) SemiBold Expanded | [`ui/fonts/LICENSE-Archivo.txt`](ui/fonts/LICENSE-Archivo.txt) |
| `ui/fonts/MosaicoText.ttf` | [Inter](https://github.com/rsms/inter) | [`ui/fonts/LICENSE-Inter.txt`](ui/fonts/LICENSE-Inter.txt) |
| `ui/fonts/Doto-Black.ttf` | [Doto](https://github.com/oliverlalan/Doto) Black | [`ui/fonts/OFL-Doto.txt`](ui/fonts/OFL-Doto.txt) |
| `ui/fonts/NotoSansSC-*.otf`, `device/NotoSansSC-Idea.otf` | [Noto Sans CJK SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC) subsets (Adobe / Google, RFN `'Source'` not used in modified names) | [`ui/fonts/OFL-NotoSansSC.txt`](ui/fonts/OFL-NotoSansSC.txt) |

## 4. Audio & Visual Assets

- **Audio**: No pre-recorded audio files or embedded PCM samples are bundled in this repository. (`tools/macaudio.swift` generates pure mathematical sine test tones at runtime.)
- **Icons & Covers**: UI icons in `design/redesign/vibe/icons/` derive from Espressif's Apache-2.0 ESP-Mosaico Vibe Mode assets; `device/icon.{svg,png}`, `website/covers/*.png`, and `docs/images/en/*.png` are original assets generated for this project under Apache-2.0.

## 5. External Windows IDD Driver Notice

Windows DISPLAY mode uses the `esp-iot-solution` `usb_extend_screen` protocol with the signed Windows IDD driver hosted on Espressif's CDN (`https://dl.espressif.com/AE/esp-iot-solution/xfz1986_usb_graphic_250224_rc_sign.exe`). That driver is an external third-party installer linked directly from Espressif's CDN and is not committed into this repository.
