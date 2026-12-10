# Board (`usbd_board`), Network (`usbd_net`), Screenshots (`usbd_screen`), Display (`app_display`), & UI Simulator (`usbd_ui`)

## 1. Board Services (`usbd_board`)

Tier-1 component (`components/usbd_board/`, depends only on `usbd_types` + BSP + Recovery + NVS):

- **Zero-source-edit configuration**: call `usbd_board_init_with_config(&cfg)` to set `nvs_namespace` (default `"port"`), `default_brightness` (default `70`), `haptic_ms` (default `10`), and AI/Boot callbacks (`usbd_board_init(...)` stays compatible).
- **AI & Boot keys**: registers `BSP_BUTTON_AI` (`BUTTON_SINGLE_CLICK` = universal Back) and `BSP_BUTTON_BOOT_GPIO` (`GPIO61`, strapping pin free at runtime, `PRESS_DOWN`/`PRESS_UP` edges).
- **Haptic Motor**: non-blocking `esp_timer` pulse via `bsp_motor_set()`, automatically honors Vibe Mode's `haptics` setting.
- **Vibe Mode Defaults Inheritance**: reads `mosaico_shared_get("system_language")` and `mosaico_shared_get("haptics")` read-only from `sysmeta/shared` as fallbacks until overridden in the configured NVS namespace.
- **Wear-conscious NVS Helpers**: `usbd_board_u8_load/save` and `usbd_board_blob_load/save` compare against stored bytes and skip Flash writes when unchanged.
- **Device Naming**: `usbd_board_device_name_prefix("MYAPP", out, cap)` formats `"MYAPP-XXXX"` from the factory base MAC.

## 2. Wi-Fi STA + Optional CDC-NCM USB-WiFi L2 Bridge (`usbd_net`)

Tier-1 component (`components/usbd_net/`, depends only on `usbd_types`; `usbx` is **optional** and auto-detected by CMake via `USBD_NET_HAS_USBX`):

- **Standalone Wi-Fi without USB**: export `--recipe wifi` (`usbd_types` + `usbd_net`) to get the full non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS + SNTP engine with zero TinyUSB dependency.
- **Zero-source-edit configuration**: call `usbd_net_start_with_config(&cfg)` to customize `nvs_namespace`, `mdns_prefix`, `sntp_server`, `tz`, `stop_port`, and `stop_payload` (`usbd_net_start()` keeps defaults).

- **Non-blocking Wi-Fi worker**: `usbd_net_scan`, `usbd_net_join`, `usbd_net_cancel`, `usbd_net_forget`, `usbd_net_reconnect` serialize work with monotonic epoch guards so stale scan/join completions can never override a newer request or cancellation.
- **Vibe Mode Wi-Fi fallback**: reads `sysmeta/shared` (`wifi_ssid` / `wifi_password`) read-only when the app has no saved network; explicit `usbd_net_forget()` keeps the board offline instead of silently falling back to Vibe Mode's credentials.
- **20 s Join Timeout & Rollback**: a failed/timed-out join automatically restores the previously saved network.
- **CDC-NCM L2 Bridge & Dynamic MAC Handover**:
  - When `usbd_net_share(true)` is active, the PC's USB CDC-NCM card takes the Wi-Fi station MAC.
  - On the PC's first frame, the board brings its own IP stack down and bridges raw Ethernet frames transparently between USB and Wi-Fi.
  - Reclaims the board's IP stack on `usbd_net_share(false)`, 3 s host absence, or UDP port `19773` payload `"PORT STOP"` (`usbd_net_set_stop_cb`).

## 3. Callback-Driven Hardware-JPEG Screenshots (`usbd_screen`)

Tier-1 component (`components/usbd_screen/`, depends only on `usbd_jpeg` + `esp_iris`, zero UI/GSP/camera dependency):

```c
static esp_err_t capture_fb(uint16_t *dst, uint32_t timeout_ms, void *ctx) {
    return my_ui_snapshot_rgb565(dst, timeout_ms);
}

const usbd_screen_config_t cfg = {
    .width = 480,
    .height = 480,
    .default_quality = 92,
    .capture = capture_fb,
    /* Optional alternate pre-encoded JPEG hook (omit if unused): */
    .alt_width = 640,
    .alt_height = 480,
    .alt_jpeg = my_camera_peek_jpeg,
};
ESP_ERROR_CHECK_WITHOUT_ABORT(usbd_screen_start(&cfg));
```

- Encodes 480×480 RGB565 in ~15–25 ms using S31's hardware JPEG engine (4:4:4 chroma for sharp text), ~10× smaller than raw RGB565 over Wi-Fi/UART Iris.
- Avoids copying 460 KB on every presented display frame.

## 4. CO5300 OLED Display & GSP (`app_display` + `main/usbd_gsp.c`)

- `components/app_display/` initializes the 480×480 CO5300 QSPI panel and touch controller for `esp_gsp_esp_lcd_start()`.
- Remember `target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,__wrap_esp_display_presenter_submit_buffer")` in `main/CMakeLists.txt` when using `esp_mosaico_gsp_iris` with custom `usbd_screen` screenshots.
- Keep `CONFIG_ESP_GSP_RENDER_TASK_STACK_SIZE=20480` and `CONFIG_BSP_CO5300_ENABLE_TE=y`.

## 5. Pure-C RGB565 UI + Vendored VUI Wi-Fi + Zero-Hardware Simulator (`usbd_ui`)

- `components/usbd_ui/` implements a portable C11 480×480 RGB565 UI (`usbd_gfx.c`, `usbd_app.c`, `usbd_pages.c`, `usbd_input.c`) driven entirely through the `usbd_platform_t` callback table—zero TinyUSB, Wi-Fi, or GSP calls inside `usbd_ui`.
- **Self-contained VUI Wi-Fi renderer**: `components/usbd_ui/vendor/vibe_vui/` vendors the lightweight VUI renderer and `vui_assets.bin` (with SHA-256 verification in `tools/prepare_vui_capacity.py`), so builds work seamlessly against `esp-mosaico-vibe` / `esp-mosaico-utils` v0.4.x (`mosaico-tools/`) without external Vibe Mode firmware sources.
- **Zero-hardware host regression**:
  ```bash
  bash tools/build_host.sh                # compiles libusbd_preview.{dylib,so} with -Wall -Wextra -Werror
  python3 tools/sim_walk.py               # runs 476 bilingual UI/touch/Wi-Fi/input assertions (154 frames)
  ```

## 6. ESP-Mosaico Vibe v0.4.x Integration, Security & Bootloader Fit

- **Framework layout**: include `${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/mosaico_idf_project.cmake` before `project()`, register `mosaico-tools/components/{esp_mosaico_app_recovery,esp_mosaico_gsp_bundle,esp_mosaico_gsp_iris}`, and include `mosaico-tools/cmake/system_update.cmake` after `project()`.
- **24 KiB Bootloader Size Fit**: `mosaico-tools` v0.4.x adds an LCD boot splash to `bootloader_components/main/`. Under pinned ESP-IDF `7b9cc1ac` + GCC 16, `CONFIG_BOOTLOADER_LOG_LEVEL_ERROR=y` exceeds the `0x6000` (24 KiB) window by 288 B. Append `sdkconfig.bootloader.defaults` (`CONFIG_BOOTLOADER_LOG_LEVEL_NONE=y`) in `CMakeLists.txt` **after** `mosaico_idf_project.cmake` and **before** `project()`—keeps QIO, rollback, NVS intent, USB DMA stop, and LCD splash intact at 19,760 B (`0x4d30`, 4,816 B headroom).
- **ESP-Iris Transport Security**:
  - Default builds **must** use UART0 (`sdkconfig.iris.uart.defaults`: 115200 baud, TX59/RX58, `TX/RX_GPIO=-1`, TCP disabled).
  - Never release a TCP build with `CONFIG_ESP_IRIS_TCP_PAIRING` unset to public users (unauthenticated port 19772 allows remote UI taps and HID injection into the attached computer).
  - Always clean stale `build/*.irisfw` whenever building without regenerating `system-update-bundle`.
