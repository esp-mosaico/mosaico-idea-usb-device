# `usbd_ui` — Portable 480×480 RGB565 UI & Host Simulator

`usbd_ui` implements the pure-C 480×480 RGB565 device UI, bilingual strings and glyph tables, the vendored Vibe Mode VUI Wi-Fi selector/keyboard renderer, and the zero-hardware host preview library (`libusbd_preview.{dylib,so}`).

## Responsibilities

- **State machine & pages** (`src/usbd_app.c`, `src/usbd_essential.c`, `src/usbd_pages.c`, `src/usbd_input.c`): HOME 6-mode launcher, per-mode control/detail sheets, bilingual symptom-based help guides, and persistent 3×3 macro keypad editor.
- **2D RGB565 renderer** (`src/usbd_gfx.c`, `src/usbd_icons.c`, `generated/`): Anti-aliased rounded rectangles, bitmap glyphs, alpha icons, and 60 px corner mask matching the CO5300 OLED panel.
- **Vendored VUI Wi-Fi** (`src/usbd_vibe_wifi.c`, `src/usbd_vibe_render.c`, `vendor/vibe_vui/`): Lightweight Vibe Mode Wi-Fi list and 4-layer ASCII keyboard; see [VIBE_WIFI.md](VIBE_WIFI.md).
- **Host simulator** (`host/preview_lib.c`, `src/usbd_fake.c`): Compiled natively on macOS/Linux by `tools/build_host.sh` and exercised by `tools/sim_walk.py` (476 checks across 154 bilingual frames) without ESP-IDF or hardware.

## Public Entry Points

- `include/usbd_ui.h` — UI lifecycle, pointer/AI-key events, state snapshot ingestion, and RGB565 frame rendering.
- `include/usbd_gfx.h` — Reusable RGB565 drawing primitives.
- `include/usbd_input_prefs.h` — Macro keypad layout serialization helpers.

## Dependencies

- **Internal**: `usbd_types` (Tier 0)
- **ESP-IDF / Registry**: `esp_rom`, `espressif/zlib` (device build); system `zlib` + `libm` (host build via `tools/build_host.sh`).
