# usbd_screen

Tier-1 callback-driven hardware-JPEG ESP-Iris screenshot backend (zero `usbd_ui`, `esp-gsp`, or camera dependency):

- Allocates PSRAM DMA-aligned RGB565 snapshot and JPEG output buffers through `usbd_jpeg_alloc`.
- Registers an `esp_iris_screen_backend_t` that invokes the caller's `capture(dst, timeout_ms, ctx)` callback and encodes via `usbd_jpeg_encode_rgb565` (4:4:4 full chroma for crisp UI text).
- Supports an optional alternate pre-encoded JPEG callback (`alt_width` × `alt_height` + `alt_jpeg`), e.g. returning a live 640×480 camera frame on demand.

Dependencies: `usbd_jpeg`, `esp_iris`, `esp_timer`.
