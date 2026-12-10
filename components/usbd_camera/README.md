# Camera capture and processing

Choose the integration level before reusing this component:

| Need | Entry | Ownership |
| --- | --- | --- |
| Send JPEGs from a custom source over USB | [`usbx_camera.h`](../usbx/include/usbx_camera.h) and [USB examples](../usbx/README.md) | Producer owns capture; USB returns each loan through `done` |
| Use PORT's sensor, preview and page behavior | [`components/usbd_cam/usbd_cam.c`](../usbd_cam/usbd_cam.c), documented in [INTEGRATION.md](INTEGRATION.md) | One capture task owns sensor handles and DMA frames |
| Convert or analyze an existing image | `factory_camera_preview.h`, `factory_vision.h`, `factory_imu.h` | Caller owns buffers and mutable state; no hardware access |
| Reuse the pinned DVP fixes | `usbd_camera_capture_*.h` and project `tools/cmake/camera_*.cmake` | Private controller hooks; not an independent camera driver |

The camera service in `components/usbd_cam/usbd_cam.c` connects the sensor service to USB
and UI. A custom JPEG producer does not need that adapter, the factory vision
workspace, or PORT's UI. The component's root include directory is retained for
compatibility; allocator wrappers and controller hooks are private integration
interfaces even though their headers are reachable.

## Pure processing helpers

Add `PRIV_REQUIRES usbd_camera` to the consuming ESP-IDF component. The copied
`factory_*` helpers use standard C and `libm`, perform no hardware I/O and
allocate no memory. For example, convert a caller-owned UYVY frame:

```c
#include "factory_camera_preview.h"

bool make_preview(const uint8_t *uyvy, size_t bytes,
                  uint32_t width, uint32_t height, uint32_t stride,
                  uint16_t *rgb565, size_t pixels)
{
    return factory_camera_preview_convert(uyvy, bytes, width, height, stride,
                                          rgb565, pixels, 320, 240, false);
}
```

Keep the input stable until conversion returns. Supply at least 320 * 240
output pixels in a separate buffer. A DMA frame can then be returned to its
capture owner; the preview is independent. USB frame loans have a different
lifetime: follow the `usbx_camera.h` callback contract.

- `factory_camera_preview_convert()` converts UYVY with BT.601 limited-range
  integer arithmetic into a clockwise-270-degree, center-cropped RGB565 preview.
  The optional mirror applies horizontally in the displayed coordinate system.
  Input width must be even and within 2–4096; height must be within 1–4096.
  A zero stride selects `width * 2`; explicit stride must be even and at least
  that size. Source bytes must cover all rows. Each output dimension is limited
  to 480; the default size macros are 448 × 320. Supply separate source and output
  buffers with their complete byte/pixel capacities. The converter uses
  `size_t rows[480]` on its caller's stack (1920 bytes on a 32-bit target).
- `factory_vision_workspace_size()` and `factory_vision_init()` create a single
  caller-owned, suitably aligned workspace. The host regression reports 252100
  bytes; a compile-time assertion bounds it to 256 KiB. Zero a camera-motion
  state separately. Use `factory_vision_set_camera_motion()` before
  `factory_vision_process()` when cached IMU samples are available.
- `factory_vision_process()` analyzes the final rotated/cropped/mirrored RGB565
  preview. Its result has up to four boxes in that same coordinate system. It
  supports motion and selected red/green/blue regions and throttles updates to
  one per 80 ms. A false return can mean a throttled frame; retain the returned
  cached result as the original caller contract requires. Mode/color/resolution
  changes and long frame gaps reset history automatically. Call
  `factory_vision_reset()` when mirroring or changing the camera source without
  changing dimensions. `factory_vision_draw()` optionally draws clipped boxes
  into a caller-owned RGB565 buffer.
- `factory_motion_bg_update()` is the internal bounded 96 × 64 integer RGB
  Gaussian-mixture helper used by vision. Its state must begin zeroed; the first
  update seeds the model. There is no model file or external inference library.
- `factory_imu_camera_motion()` consumes cached acceleration in mg and gyro in
  0.1 degrees/second. Its result is 0 (still), 1 (handheld movement), or 2 (rapid
  movement/settling). Invalid/unavailable samples clear its history. The optional
  `factory_imu_update()` tilt helper is also pure and retains the canonical
  first-pose centering behavior; callers must pass valid state/sample/output
  pointers.

Each mutable workspace/state and destination buffer needs a single owner or
external locking; these helpers add no locks. Keep source frames stable while
converting and do not draw over a frame another task or USB transfer is reading.
These are local preview/analysis helpers: the converter's 480-pixel output limit
does not support producing a 640 × 480 UVC frame. Retain the product's separate
full-size USB camera path. Hardware capture, source-format negotiation, cached
IMU acquisition, lifecycle synchronization, performance, and physical rotation
still require integration and device verification.

## Provenance

This component copies the pure C camera helpers from
`demo/mosaico_factory_test/components/app_factory/`. All eight copied source and
header files are byte-identical to that project's working copy at migration.
Their original `factory_*` names and Apache-2.0 notices are retained for parity.
The source repository HEAD was `32c1be9e9d23c475e60dbbc4e0ebdac6dd6d480f`;
the file hashes below identify the exact migrated content, including any source
working-copy changes. No camera driver, framework renderer, sensor service, or
factory application state is included.

| Copied file | SHA-256 |
| --- | --- |
| `factory_vision.c` | `abf0d091dbcdb665812c4cd75ba8e2ba0d9310264a5b658af2e47b492b4a63e7` |
| `factory_vision.h` | `5b65f6d33abafbcb6020d4157a15be7c18348559c34e0e2ccca8b9ab7ed946cb` |
| `factory_motion_bg.c` | `75c3e7e4bc6dc48f0cd573c4679f9ccb91b4d98825af9e2b2764502133b313dc` |
| `factory_motion_bg.h` | `a3c755670b87838a0d8f77e88212280f5d5d2706c73eb3755f1fe8542d0a025c` |
| `factory_camera_preview.c` | `2284228da8fdf8fa3f28a2463945703ac82df648af262662cc5888e5bca1f5c3` |
| `factory_camera_preview.h` | `6eecc4e1e05325607de41b56916313048dda5e80af6e72cf12d79864771a5491` |
| `factory_imu.c` | `c81e1dcb6d08c768e4ccbdfc973750ebf9f7e5470c9b0b1c1f8a9d4b5919d0ad` |
| `factory_imu.h` | `e0b0abf64e86e0456a5e6668594c6dcca6f0412fdba3ae2dc27a6594a70a31ad` |

## Host verification

The canonical `host/tests/test_vision.py`, `test_camera_preview.py`, and
`test_imu.py` passed against these copied files with AddressSanitizer and
UndefinedBehaviorSanitizer. Only the Python driver component path was rebound;
the embedded C test bodies were unchanged. Motion-background coverage is part
of the vision suite, including motion/still/exposure/jitter, multiple regions,
tracking, color shades/noise, mirroring, clipping, and lifecycle. Converter tests
include padded rows, VGA/HD inputs, invalid/truncated input, and output canaries.

Run the committed suites from the PORT project root:

```sh
python3 tools/test_camera.py
# Or run an affected contract directly:
python3 components/usbd_camera/host/tests/test_capture_pool.py
```

The original three algorithm test bodies are committed in `host/tests/` without
changes. Their Python drivers select this component and the shared host compiler
helper. On macOS the helper prefers Homebrew LLVM, supplies the active SDK
explicitly, and falls back to Swift Clang or `cc`; `CC` overrides the selection.
On other hosts it selects `clang` or `cc`. The suites require ASan/UBSan support;
the codec wrapper additionally reads the pinned managed JPEG header. Resolve
device dependencies first and keep the pinned SDK prerequisite available at
`PORT_IDF_PATH` (default `~/.espressif/esp-idf-pinned-7b9`). Driver tests regenerate
their inputs with the production SHA-checked patchers; a retained `build/` tree
is not required. Logs and the machine-readable suite summary are
written to ignored `build-test/factory-camera/host-suite/`. Only the affected check needs to run; generated results are disposable and are
not inputs to another test.
