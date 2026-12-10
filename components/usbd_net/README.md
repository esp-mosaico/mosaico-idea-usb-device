# usbd_net

Tier-1 reusable ESP32-S31 Wi-Fi STA + optional USB CDC-NCM L2 bridge (zero `usbd_ui` dependency):

- **Standalone or bridged**: CMake automatically detects whether `usbx` is present in the build (`USBD_NET_HAS_USBX`). Without `usbx`, `usbd_net` compiles cleanly as a standalone Wi-Fi STA + Vibe Mode fallback + mDNS + SNTP service.
- **Configurable initialization**: call `usbd_net_start_with_config(&cfg)` to customize `nvs_namespace` (default `"port"`), `mdns_prefix` (default `"port"`), `sntp_server`, `tz`, `stop_port` (default `19773`), and `stop_payload` (`usbd_net_start()` remains a compatible default wrapper).
- **Non-blocking Wi-Fi STA**: worker-serialized scan / join / cancel / forget / reconnect with epoch guards and 20 s join timeout rollback.
- **Vibe Mode Wi-Fi inheritance**: reads `sysmeta/shared` (`wifi_ssid` / `wifi_password`) read-only when the app has no locally saved network; explicit `usbd_net_forget()` stays offline instead of silently falling back.
- **USB-WiFi L2 Ethernet bridge** (when `usbx` is present): hands the station MAC to the PC's CDC-NCM interface on first host frame, steps the board's own IP stack aside, and reclaims it on mode exit, 3 s host absence, or UDP stop datagram.

Dependencies: `usbd_types`, `esp_wifi`, `esp_netif`, `esp_event`, `mdns`, `esp_iris`, `esp_mosaico_app_recovery`, `nvs_flash` (plus optional `usbx`).
