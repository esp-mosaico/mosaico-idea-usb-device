# Shared Vibe Wi-Fi integration

PORT links the framework's original lightweight Vibe renderer and baked Wi-Fi
widgets. `usbd_vibe_render.c` includes a private build copy of upstream
`light/vui.c`; only its static list bound changes from 16 to `USBD_APS` (24).
`vui_decode.c` and `vui_assets.bin` are compiled/embedded from the read-only
framework. This reuses the production list, scrolling, keyboard layers, key
preview, touch cancellation, fonts and Wi-Fi/password page geometry. The host
preview links the same source and resource bytes through Vibe's embed script.

`tools/prepare_vui_capacity.py` generates the identical adaptation for host and
device builds and pins the reviewed upstream source. The framework checkout
remains read-only. This preserves every scan result: passing 17–24 networks to
the original 16-row list rejected the whole update and produced a blank list.
The wrapper asserts capacity compatibility at compile time; the controller
also checks list-update results instead of treating a rejected update as loaded.
List state remains in PSRAM through Vibe's existing allocator.

The small `usbd_vibe_wifi.c` controller binds PORT's asynchronous platform
callbacks. It does not start Vibe's factory display tasks or its independent
Wi-Fi driver. PORT retains station ownership because its CDC-NCM bridge must
temporarily hand the station's IP stack to the computer. Credentials remain in
the existing PORT namespace; Vibe's shared credentials are read as a fallback
without being overwritten. Wi-Fi configuration never creates another station.

Back cancels an owned join and clears the password projection before returning
to the caller. A join initiated from Network returns to Network on success;
other callers retain the network list and their Back route. Saved reconnects
use a platform callback without exposing the credential to the UI. Forget is
confirmed by PORT before dispatching the asynchronous platform operation.
The prototype's current-network details table is a secondary PORT page reached
from the full original Vibe connection card. VUI's small inline Forget control
and its text are hidden through public visibility bindings. Forget remains in
the details page as a full-size confirmed action; the card shows a subtle
chevron and keeps one 448 × 80 touch target.

All callbacks, polling, input and rendering run on the UI owner thread. Only
backend services own radio work. The Vibe renderer copies its 364,149-byte
compressed resource bundle into about 1.64 MB of PSRAM once and reuses it across
visits. Normal device rendering shares PORT's native RGB565 framebuffer, without
a second full-frame buffer. A scratch buffer is only needed for an unusual host
framebuffer stride. Initialization failure is reported to the caller; there is
no copied Wi-Fi renderer as a fallback.

`ui_vibe_wifi_hit_list()` reads the original renderer's actual native hit list
for simulator probes. Keyboard hits include the upstream action and codepoint.
The only added hit is the current-card details link (`act=60000`); production
keyboard/list input remains in upstream VUI. Closing a PORT overlay must call
`ui_vibe_wifi_invalidate()` so VUI repaints the covered pixels.

Vendored source snapshot (extracted from `esp-mosaico-utils` `be151ae0`;
`esp-mosaico-utils` v0.3+ distributes Vibe Mode as a prebuilt recovery bundle only):
`components/usbd_ui/vendor/vibe_vui/`.
Password admission uses the same `factory_network_credentials.h` inline
validator as Vibe: 8–63 bytes or 64 hexadecimal digits. Chinese dynamic labels
are checked against the actual baked font used by each VUI binding, rather than
assuming that every glyph in the source font is present in the resource bundle.
