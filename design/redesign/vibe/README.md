# Shared Vibe Mode UI reference

The icons in `icons/` are unchanged copies of the project's Vibe Mode assets.
Help uses Vibe's question mark; Language uses its globe.

- Canonical firmware assets:
  `src/esp-mosaico-vibe/submodule/esp-mosaico-utils/esp-mosaico-vibe-mode/firmware/vibe-mode/ui/assets/icons/`
- Signal-bar assets and the HTML reference geometry:
  `src/esp-mosaico-utils-ui/esp-mosaico-recovery/docs/vibe-mode-0.3-design/`
- Layout source: `tools/build_design.py`, functions `wifi`, `wifi_network`,
  `entry_page` and `keyboard_keys`; current firmware counterpart:
  `firmware/vibe-mode/tools/vibe_design.py`.

`../vibe-wifi.mjs` adapts the Wi-Fi list, network details and password entry to
PORT's existing simulated connection actions. `../vibe-wifi.css` retains Vibe's
480-pixel layout, grayscale palette, signal tiles, left-aligned title, 80-pixel
rows, 64-pixel password field and native 42 × 50 keyboard geometry.
The four character layers retain PORT's firmware-compatible ASCII set.

The Wi-Fi heading still states the supported 2.4 GHz scope. A saved profile can
be reconnected, inspected and forgotten. Joins started by Network return to
Network; joins started by Settings return to the Wi-Fi list. PORT's simulated
traffic sharing uses a computer-owned IP instead of displaying a device IP.
Passwords and connection state remain transient and never reach a device API.
This HTML reference does not link or change Vibe Mode firmware components.
