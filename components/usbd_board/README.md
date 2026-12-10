# usbd_board

Tier-1 reusable ESP-Mosaico board services (zero `usbd_ui` dependency):

- **Configurable initialization**: call `usbd_board_init_with_config(&cfg)` to customize `nvs_namespace` (default `"port"`), `default_brightness` (default `70`), `haptic_ms` (default `10`), and AI/Boot button callbacks (`usbd_board_init()` remains a compatible default wrapper).
- **Keys**: AI button short press (`bsp_iot_button_create`) + Boot key (`GPIO61`, press/release edges).
- **Haptics**: non-blocking motor pulse via `esp_timer` + `bsp_motor_set`.
- **Vibe Mode defaults inheritance**: read-only `mosaico_shared_get("system_language" / "haptics")` fallback until overridden locally.
- **Wear-checked persistence & identity**: `usbd_board_u8_load/save`, `usbd_board_blob_load/save` (skip Flash writes when unchanged), and MAC-derived device name (`usbd_board_device_name_prefix`).

Dependencies: `usbd_types`, `esp-mosaico-bsp`, `esp_mosaico_app_recovery`, `nvs_flash`, `esp_timer`.
