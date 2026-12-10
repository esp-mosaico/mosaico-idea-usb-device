# usbx

`usbx` owns PORT's single ESP32-S31 OTG High-Speed device port. An owner task
runs TinyUSB and switches between six descriptor sets without rebooting.
Applications use the headers in `include/`; `usbx.h` remains a compatible
umbrella. Existing mode values and function signatures are retained. STORAGE
appends a mode and snapshot fields; rebuild consumers with these headers.

| Header | Application API | Implementation |
|---|---|---|
| [`usbx_core.h`](include/usbx_core.h) | Initialization, asynchronous mode selection, state snapshot | `usbx_core.c`, `usbx_lifecycle.inc` |
| [`usbx_camera.h`](include/usbx_camera.h) | UVC capabilities, COMMIT requests, borrowed JPEG frames | `usbx_video.c` |
| [`usbx_audio.h`](include/usbx_audio.h) | Local speaker/microphone mute; audio status is in the core snapshot | `usbx_audio.c`, `usbx_audio_control.c` |
| [`usbx_hid.h`](include/usbx_hid.h) | INPUT keyboard, consumer keys and relative mouse | `usbx_hid.c` |
| [`usbx_display.h`](include/usbx_display.h) | Received RGB565 frames, panel touch and mirror right button | `usbx_display.c` |
| [`usbx_net.h`](include/usbx_net.h) | CDC-NCM receive/transmit loans and link state | `usbx_net.c` |
| [`usbx_storage.h`](include/usbx_storage.h) | Register a writable 512-byte-sector block backend | `usbx_storage.c` |

`usbx_desc.c` and `tusb/` define the USB identity, interfaces and endpoint
layout; `usbx_priv.h` is internal. AUDIO uses UAC1, while DISPLAY retains its
separate UAC2 speaker/microphone function. The default mode transaction closes
producer admission, detaches, drains loans, deinitializes the old stack and
rebuilds it before reconnecting. The DWC2 ISO/IRQ lifecycle fixes and microphone
epoch gate are part of this implementation.

## Build dependency

An ESP-IDF consumer adds `usbx` to its component dependencies:

```cmake
idf_component_register(SRCS "main.c" PRIV_REQUIRES usbx freertos)
```

Use `REQUIRES usbx` if your component's own public headers expose these types.
`usbx` publicly requires `esp_common` for `esp_err.h`; its hardware, FreeRTOS,
timer, codec/I2S and memory dependencies stay private in its `CMakeLists.txt`.

This repository supplies TinyUSB through the BSP dependency graph, pinned to
`espressif/tinyusb` 0.21.0~2 in `dependencies.lock`. Keep that lock and the
component's `tusb/` and `tools/` directories together. CMake selects PORT's
`tusb_config.h` for TinyUSB, generates checked audio and DWC2 source corrections
inside the build directory, and links the two targets so class callbacks resolve
to this component. It fails configuration when the pinned source shape changes;
managed dependencies and ESP-IDF sources are not edited.

The current hardware adapter uses the S31 UTMI HS PHY, Mosaico BSP pins and
ES8311/APLL audio. DISPLAY reserves five 480×480 RGB565 PSRAM buffers during
initialization, even when starting in another mode. Reusing only HID or UVC
still initializes these existing function resources. Porting to another board
requires adapting that hardware and memory configuration, rather than copying
the headers alone. Build this project through [`tools/build.sh`](../../tools/build.sh)
and keep USB console/Iris ownership disabled as in `sdkconfig.defaults`.

Microphone capture uses 36 dB of ES8311 analog gain (6 dB hardware steps),
configured once when the codec opens. USB PCM is passed through without digital
gain or normalization; local and host mute remain independent.

## Start and select a mode

```c
#include "esp_err.h"
#include "usbx_core.h"

void app_main(void)
{
    /* Optional: override USB manufacturer/product strings before usbx_init(). */
    static const char *const names[USBX__COUNT] = {
        [USBX_INPUT] = "MyApp Macro Pad",
    };
    usbx_set_identity("MyOrg", names);
    ESP_ERROR_CHECK(usbx_init());
    ESP_ERROR_CHECK(usbx_switch(USBX_INPUT));
}
```

Call `usbx_init()` from application startup. Successful repeated calls do
nothing; concurrent initialization returns `ESP_ERR_INVALID_STATE`. Setup
failure unwinds the queues, frame allocations, worker tasks and PHY, so a later
call can retry. If PHY release itself fails, its handle remains owned and further
initialization is rejected until reset. There is no public runtime deinit.

`usbx_switch()` is nonblocking and task-only. `ESP_OK` means the request entered
the four-entry queue. The owner coalesces pending requests to the newest one;
it may already be processing an earlier request. A full queue returns
`ESP_ERR_TIMEOUT` without publishing the rejected mode. `USBX_NONE` requests
detach. `usbx_supported()` reports the six function modes, excluding NONE.

Read `usbx_get_state()` to observe progress: `mode` is the latest accepted
request, and `link` reports OFF, LINKING, NOHOST or LINKED. State counters are
observational snapshots, not a completion fence. A failed stack rebuild tries
the previous mode once, then stays offline if rollback also fails; it does not
retry forever. A newer queued request is retained across that rollback.

## Export a USB drive

Register `usbx_storage_backend_t` with `usbx_storage_configure()` before
selecting `USBX_STORAGE`. The application supplies open/read/write/sync/close
callbacks, leaving NAND, SD or other block storage independent of TinyUSB.
See `main/usbd_gsp.c` for the adapter and
[`usbd_storage`](../usbd_storage/README.md) for PORT's retained NAND volume.

All backend calls run serially on the USB owner task. Each WRITE(10) payload
is synced before its success status; failed storage I/O marks the volume
unavailable instead of acknowledging data loss. SCSI flush, host eject and
PREVENT/ALLOW MEDIUM REMOVAL are supported. USB reset clears the old host's
removal lock without touching backend handles from the IRQ.

Selecting STORAGE again reconnects an ejected disk through fresh enumeration.
Other modes retain their previous same-mode behavior. Before switching modes,
eject on the host: device-side sync cannot commit a host's filesystem cache.
PORT's UI blocks switching while the host removal lock is set and warns before
disconnecting active, unejected media. A local FAT mount must never share the
volume with the USB host.

## Send HID input

Include `usbx_hid.h` and send events from an application task while INPUT is
linked. `mac` selects the platform shortcut mapping:

```c
usbx_hid_key(USBX_KEY_COPY, true, true);   // macOS: Cmd+C down
usbx_hid_key(USBX_KEY_COPY, true, false);  // release
usbx_hid_mouse(12, -4, 0, 0);             // relative motion
usbx_hid_mouse(0, 0, 0, 1);               // left button down
usbx_hid_mouse(0, 0, 0, 0);               // release
```

The report queue is bounded and best effort; these void APIs do not acknowledge
host delivery. Always pair presses with releases. Mode transitions clear pending
reports. Mouse motion accumulates and is sent in steps up to ±127.

## Supply UVC JPEG frames

For a VGA JPEG source, omit `prepare`: CAMERA publishes its 640×480 fallback.
Camera index 0 is the real-camera source; index 1 is the separate VGA Sign.
The application encoder must produce the geometry and interval requested by
the current host COMMIT. Two application buffers allow a new JPEG to replace
the current one while the previous transfer finishes; the newest JPEG is
repeated at the host's rate until replaced.

This example receives two distinct application-owned buffers. The encoder runs
in the producer task, writes at most `capacity` bytes, and returns zero on failure.
Initialize `usbx` before `jpeg_source_start()`. Keep the buffers and callback
context alive until every loan has returned.

```c
#include <assert.h>
#include <stdatomic.h>
#include "usbx_camera.h"

typedef struct {
    uint8_t *bytes;
    size_t capacity;
    atomic_bool loaned;
} jpeg_slot_t;

static jpeg_slot_t slots[2];
extern size_t app_encode_jpeg(const usbx_camera_request_t *request,
                              uint8_t *dst, size_t capacity);

static void jpeg_done(int cam, uint8_t *jpeg, void *ctx)
{
    jpeg_slot_t *pool = ctx;
    assert(cam == 0);
    for (unsigned i = 0; i < 2; ++i) {
        if (pool[i].bytes == jpeg) {
            atomic_store(&pool[i].loaned, false);
            return;
        }
    }
    assert(false);
}

static void jpeg_source_start(uint8_t *a, uint8_t *b, size_t capacity)
{
    assert(a && b && a != b && capacity);
    slots[0].bytes = a;
    slots[1].bytes = b;
    for (unsigned i = 0; i < 2; ++i) {
        slots[i].capacity = capacity;
        atomic_init(&slots[i].loaned, false);
    }
    usbx_camera_set_done(jpeg_done, slots); // register before any offer
    ESP_ERROR_CHECK(usbx_switch(USBX_CAMERA));
}

static void jpeg_produce_once(void)
{
    usbx_camera_request_t request;
    if (!usbx_camera_get_request(0, &request) || !request.committed) return;
    for (unsigned i = 0; i < 2; ++i) {
        bool expected = false;
        if (!atomic_compare_exchange_strong(&slots[i].loaned, &expected, true)) continue;
        size_t size = app_encode_jpeg(&request, slots[i].bytes, slots[i].capacity);
        if (!size || size > slots[i].capacity) {
            atomic_store(&slots[i].loaned, false); // no USB offer was made
            return;
        }
        (void)usbx_camera_offer_frame(0, slots[i].bytes, size,
                                      slots[i].capacity, request.generation);
        // USB owns the loan on both acceptance and rejection. Only done returns it.
        return;
    }
}
```

For valid camera index/non-NULL data, `offer_frame` always transfers ownership.
A stale generation, invalid size or pending withdrawal returns the buffer through
`done`, possibly synchronously before `offer_frame` returns. `true` means admitted,
not that a host consumed the frame. Mark the loan before calling; never free,
rewrite or release again based on that return value. Reoffering an already-owned
pointer creates no extra loan. Source bytes are read-only to USB and need no
padding beyond `size`; do not share one loan across camera indices.

`done` can run in the USB owner task or a submitting task, including concurrent
submissions. It must be thread-safe and nonblocking. Register it before the first
offer and do not replace it while any loan remains. The example uses atomics
because setting a flag after the offer would lose a synchronous return.

`generation` changes when USB cancels an old stream, including COMMIT, reset and
withdrawal. Use it to reject obsolete work. `commit_id` advances only on a valid
host COMMIT; withdrawal is not a new COMMIT. To stop a producer, stop and join
its encoding/submission work, call `usbx_camera_withdraw()`, and wait for all its `done` callbacks before freeing
buffers or capture resources. An observed generation change acknowledges
cancellation progress; it does not fence callbacks that are still returning loans.

For native sensor capabilities, install `usbx_camera_set_prepare()` before
selecting CAMERA. The USB owner invokes it while detached, after returning all
real-camera loans. It may wait boundedly for the camera worker, but must not call
USB APIs. Supported native caps are OV3640 2048×1536 and SC101IOT 1280×720;
unsupported caps or a prepare error fall back to VGA. `usbx_camera_refresh()`
requests the same detached capability transaction when CAMERA is selected.
Keep prepare/context fixed across an in-flight call. The product sensor owner
and checked capture teardown are described in the
[camera integration map](../usbd_camera/README.md).

## Other function contracts

| API | Ownership and execution context |
|---|---|
| `usbx_set_local_mute(mic, muted)` | Task context. `mic=false` selects speaker; host mute/volume remain independent. |
| `usbx_display_take()` / `release()` | Task context. A taken 480×480 native-order RGB565 frame stays borrowed until exactly one release, including after a mode switch. New frames replace only untaken frames. |
| `usbx_display_set_sink()` | Configure before DISPLAY starts. The nonblocking USB-task callback gets first refusal: `true` takes a loan requiring release, `false` leaves it for `take`. Unregistering does not wait for an in-flight callback; keep its context alive. |
| `usbx_display_touch()` / `right_button()` | Task context. Touch uses HID and, once requested, the mirror vendor transport; right button uses only that mirror transport. |
| `usbx_net_set_io()` / `set_mac()` | Set after init and before NETWORK starts. Keep callbacks/context fixed until detached and all tokens returned; MAC takes effect at the next enumeration. |
| `usbx_net_send()` | Task context. Keep Ethernet bytes readable until `release(token)`. Each send is a distinct loan; release can run synchronously in the submitter on rejection or later in the USB task after copying/dropping. A release callback is required for sending. |
| Network `rx` / `rx_room()` / `link()` | `rx` runs in the USB task and borrows its bytes only until return. `false` means busy; after room returns call `rx_room` from a task to retry. Both network callbacks must be nonblocking. `link` publishes the external bridge's carrier state. |

Use the [native checks](tests/README.md) that cover the function being changed.
On hardware, verify cold start, rapid mode changes, host reset/suspend/unplug,
and exactly-once frame/token returns before capture teardown. Audio additionally
needs real playback/recording; UVC needs host COMMIT/profile changes. Native
spies do not exercise the PHY, codec or desktop driver.
