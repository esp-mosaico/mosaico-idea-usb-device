# usbd_types

Tier-0 header-only shared value types (`usbd_types.h`) with zero ESP-IDF or UI
dependencies.

Allows Tier-1 platform components (`usbd_board`, `usbd_net`) to compile and be
reused in any ESP-Mosaico / ESP32-S31 application without pulling in `usbd_ui`
or `main/`.
