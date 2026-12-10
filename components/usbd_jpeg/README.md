# usbd_jpeg

Tier-1 serialized ESP32-S31 hardware JPEG encoder and DMA/cache-aligned PSRAM allocator (zero `usbd_ui` dependency):

- `usbd_jpeg_alloc(size, output, &allocated)`: allocates aligned PSRAM buffers suitable for hardware JPEG DMA (no internal-RAM fallback).
- `usbd_jpeg_encode_rgb565`: RGB565 little-endian input, selectable 4:4:4 (`full_chroma=true`, crisp text) or 4:2:2 subsampling.
- `usbd_jpeg_encode_yuv422`: tightly packed UYVY (`U,Y0,V,Y1`) input to 4:2:2 JPEG (handles the pinned S31 driver's `YVYU` enum naming quirk).
- Thread-safe: internal mutex serializes hardware encoder access across UI screenshots and UVC camera streams.

Dependencies: `esp_driver_jpeg`, `esp_mm`, `heap`, `freertos`.
