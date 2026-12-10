# Native camera integration

`components/usbd_cam/usbd_cam.c` is the owner of sensor handles, DMA-frame loans, analysis and
local-preview publication. The unchanged factory algorithms and capture fixes
are listed in `README.md` and `tools/factory-camera-dependencies.json`.

For a different application, start with the [integration map](README.md) and
[`usbx` examples](../usbx/README.md). This file describes the existing product
adapter and hardware constraints. Its order is intentional: register `prepare`
and `done` callbacks, let the detached USB worker prepare capabilities, read the
current COMMIT generation, then offer buffers. On stop or a generation change,
withdraw the old frames and wait for every USB/preview loan before returning
MMAPs and deleting the sensor. A failed teardown retains its handles for retry.
Never stop the sensor or free its DMA/MMAP resources from a USB `done` callback;
return that loan to the capture owner instead. A separately allocated JPEG copy
may instead be released by its own nonblocking `done` callback.

Camera entry and return from Sign default to Preview only. This keeps sensor
capture, hardware JPEG and the real local picture, but never creates a vision
workspace or camera IMU executor until detection is explicitly selected in More.
Returning to Preview frees vision and requests checked release of owned IMU
sampling. Shared IMU ownership is preserved; the blocked internal executor may
remain allocated after its first use. Diagnostics report the selected analysis
mode separately from the volatile pipeline comparison mode.

The detected native sensor format table determines USB capabilities while the
USB device is detached. OV3640 (PID 364c/3641) exposes 2048x1536 baseline JPEG;
SC101IOT (PID da4a) exposes 1280x720 UYVY with hardware JPEG encoding. Both keep
VGA as the explicit UVC default (frame2); native remains frame1. SC101IOT VGA defaults to25fps; native720p remains15fps.
The separate Sign camera stays640x480/30fps. Mode VID/PIDs,
serials and Sign-first/Real-last function ordering remain unchanged.
SC101IOT HD retains the verified vendor15fps timing; OV native JPEG remains10fps.
The VGA source uses the factory centered640x480 crop with the vendor25fps PLL/PCLK.
HTS/VTS experiments did not produce real30fps: HTS1389/VTS750 stayed at25fps,
while HTS1666/VTS630 fell to about15fps. Both experimental tables were removed.
The production VGA timing keeps the unchanged vendor25fps register sequence;
only its output crop differs. USB advertises25fps, matching fresh-frame capture.
The capture sampling domain uses PLL120M/1.
Volatile controls retain15/25fps sensor timings, the old/2 clock and all four
sensor PCLK phases for same-boot comparisons. No control changes a live sensor:
the capture owner drains and closes the old controller before applying them.

Raw EOF processing first proves DMA stop/reset safety. Up to2 isolated short
frames missing at most256 bytes may be discarded and the next transaction armed.
Zero-size/error frames are requeued by the BSP and never reach JPEG or USB.
Large, abnormal or persistent faults keep the checked stop/reopen path. Recovery
state and counters are lock-free words in internal DRAM; its ISR function is in
IRAM. A strict volatile control restores the old restart policy. Dedicated
fault-injection gates execute the actual patched EOF callback and reject unsafe
stop, oversized loss and abnormal EOF; neither frame-validity check is relaxed.
The last valid preview remains live through a transient discarded frame; only
sustained or unsafe loss marks the camera unavailable.

When the PC captures, admission of local preview/analysis is limited to5fps
before any source-row copy. Missed slots are skipped without waiting or catch-up;
USB JPEG is offered first. Outside host capture, local preview runs at its normal
cadence. A busy preview mailbox drops local work immediately.

While detached, SC101IOT reserves two 1843200-byte, 128-byte-aligned PSRAM DMA
frames before host profiles or preview/Sign buffers can fragment the heap.
The fitted SC module retains both raw slots and JPEG outputs across USB pause
and changes to other USB modes. Only module removal releases the idle banks.
Small background/UI allocations can outlive USB initialization and otherwise
split a released HD bank. The resident reserve uses about4.5MiB of PSRAM;
Display frame buffers are independently reserved at startup. On mode re-entry,
a previously identified SC module checks the banks before creating probe/driver metadata. The hint never
substitutes for a fresh sensor probe; a changed sensor still replaces the policy. Both
raw MMAPs lease separate slots and alternate without another large allocation. At EOF the
driver selects the other queued frame before delivering the completed one;
a single MMAP would send every other sensor frame into the discard path.

The shared Vibe Wi-Fi renderer keeps its original assets and behavior, but
PORT retires its inflated resources on the next UI tick after leaving the
Wi-Fi/list/password/detail group. Destruction waits for event callbacks to
unwind; detail/forget retains its controller. Re-entry recreates the original
component from the current network snapshot. This prevents an inactive1.8MiB
renderer from pinning the large capture/JPEG heap holes through USB pause,
mode re-entry or profile changes. Native host gates cover 428 interactions and
132 frames across the Chinese and English UI journeys.

Both native hardware-JPEG output buffers (512KiB each) are also reserved while
USB is detached, before camera preview or the Vibe Wi-Fi resources are created.
They remain allocated across idle camera pages, Settings/Wi-Fi, VGA/HD and other
USB modes while the camera module remains fitted. Mode exit returns USB loans
and stops capture; checked module removal also releases the banks. Without this reserve, a later host open can fail
on a fragmented512KiB allocation despite enough total PSRAM and repeatedly
restart capture. Partial allocation preserves existing buffers for retry;
occupied outputs reject release. The host reserve gate covers100 VGA/HD uses
with new allocation disabled, allocation faults and a premature-free control.

The unexposed discard path uses a private 4096-byte PSRAM sink. Its reviewed
DMA descriptor builder points every normal-sized chunk at the same sink while
retaining the full frame's descriptor lengths and EOF tail. Cache invalidation
is limited to that actual allocation, and the sink cannot be exposed as an
image. Busy producers therefore discard safely without overwriting a loaned
MMAP and without a third full-HD allocation. Normal frame descriptors and
non-SC cameras retain the original buffer layout. The discard sink is released after checked controller teardown. Raw/JPEG
reserves stay allocated while the camera module is fitted, including USB pause
and other app modes. All active MMAPs/loans/controllers still stop during pause
or mode exit. Module removal releases the banks after checked
controller/buffer teardown; failed teardown retains
their ownership. VGA/HD changes retain both HD-sized slots, even for VGA or the one-buffer test
control. This also prevents the small V4L2 metadata from splitting a just-freed
HD frame into a block8192 bytes too short for a later HD request.

Host gates exercise 6508 production descriptor geometries with bounded writes,
normal-buffer identities and canaries, plus an advancing-sink negative control.
The reserve test covers allocation failure, two disjoint raw MMAPs, the real
video allocator capabilities, sink teardown refusal, 400 concurrent exclusive
borrow attempts and overlapping-loan negative controls. `test_sensor.py` covers
runtime profile selection at15/25fps and rejects SC101IOT HD25fps regardless of table order.

OV native JPEG bytes are validated and passed unchanged to USB. There is no
full-resolution RGB allocation and no local annotation or mirror in the host
feed. Local preview decodes to a VGA scratch buffer, center-crops and rotates
into a 480x360 analysis picture, then publishes two pinned 320x240 RGB565 planes.
A VGA host COMMIT selects the sensor's actual 640x480 UYVY profile and the hardware
JPEG encoder. It never decodes 3MP merely to re-encode VGA. Profile changes are
drained and reopened in both directions.
SC raw capture compacts the exclusively held MMAP in place without changing
UYVY channel order, encodes and offers the full selected geometry first, then
copies a bounded local-preview packet and returns the frame. See `JPEG_PREVIEW.md` for decoder bounds.

The pinned encoder selector is named `JPEG_ENCODE_IN_FORMAT_YUV422` / YVYU,
but the S31 DMA byte layout is U,Y0,V,Y1, matching the IDF JPEG documentation's
YUV422 diagram. Reordering to the enum's name substitutes chroma for luma and
causes green/magenta VGA video; preserve the native UYVY bytes.

Large allocations use PSRAM: capture and backup, JPEG pools, decoder scratch,
factory vision workspace, analysis RGB, Sign compositor and pinned previews.
The Sign compositor is allocated only when a host first requests it and then
retained because USB may cache that still. A single bounded PSRAM mailbox copies
a native JPEG or holds the factory-converted raw preview. The preview worker
decodes, analyzes and publishes independently; a busy mailbox drops preview
work without delaying native USB. Source, configuration and stop epochs prevent
stale publication. Stop waits for a checked worker acknowledgement. Its compute
stack is explicitly in PSRAM. Sensor SAMPLE/RELEASE operations execute through
a serialized 6 KiB internal-stack helper because the IRAM-safe I2C driver requires
internal read buffers. It is created on the first camera sample, after network
startup, rather than reserving the radio's startup heap during camera init.
No flash/NVS or peripheral I2C call runs on the compute
stack. The software JPEG allocator helpers are narrowly redirected to PSRAM;
hardware JPEG/DMA and generic heap allocation remain capability-aware.

On S31, capture, Sign encoder and IMU executor stacks prefer internal RTC fast RAM, with an
internal-RAM fallback. Both cores can access this byte-addressable memory and
the IRAM-safe I2C checks accept it. It cannot serve DMA, so placing these stacks
there preserves 20 KiB of DMA-capable RAM for HD DVP descriptors and the panel's
SPI bounce buffers. Pixel/analysis storage remains in PSRAM. Diagnostics report
both stack placements and the DMA heap's free/largest block separately; total
internal free includes RTC memory and cannot establish DMA headroom.
The project `app_display` adapter limits LCD SPI transfers to one DMA descriptor
(about 4 KiB) and one queued transaction. This bounds late bounce-buffer
allocation while capture is active; pixel bytes, completion callbacks and the
BSP's disabled direct-PSRAM DMA policy remain intact. The camera hardware lease
also owns flash GPIO34 and releases its reservation with the flash off.
Raw UYVY uses a 691200-byte sampled-row packet for either VGA or720p. Capture
copies contiguous cropped source rows without color conversion. The other core
converts backward into a disjoint upper RGB565 workspace with identical factory
integer arithmetic, then transposes small tiles into the lower analysis plane.
The unchanged recognition sees exactly the same480x360 pixels. Frozen in-place
and scalar converters remain available for controlled comparisons. The host
packet gate checks1236 geometries against the unchanged factory converter,
including padding/flip/upscaling, callback failure and inaccessible source frames,
with ASan/UBSan and corrupt-transpose negative controls.

PPA is an optional experiment (`-DUSBD_CAMERA_PPA=ON`), default OFF. Its RGB565
transpose uses1:1 scaling to preserve pixels, verifies a non-square test pattern
and the first real image, and falls back to tiled CPU on failure. A development
mode checks every image. The tested wrapper passed exactness checks but the
parallel PPA/JPEG/display experiment produced short DVP frames and multi-second
capture recovery. Keep it disabled in normal builds until the shared DMA path
is stable. The project includes the pinned DMA-draining restart backport.
Compressed native JPEG retains the1MiB mailbox. Profile changes drain/free the
old mailbox. No borrowed camera frame or I2C pointer crosses to the PSRAM stack.

Capture and USB execute on core0; preview/recognition and its internal-stack
IMU executor use core1. Capture priority6 precedes compute priority4. The full
host JPEG is offered before optional packet copying, and a busy preview mailbox
skips local work immediately. No recognition completion is awaited by capture.
Read-only diagnostics expose actual core IDs, copy/consumer costs and drops.
Development RPC0x1001/method3 accepts0=packet async(default),1=scalar inline,
2=frozen scalar async reference,3=preview paused with allocations retained,
4=in-place packet reference,5=tiled CPU,6=PPA with full-frame verification when
compiled in. Method4 accepts1/2 raw MMAPs; normal operation uses2. Both controls
change only at a checked job/capture boundary and reset at boot.
These settings are volatile and outside the product UI. Do not take screenshots
or send control requests inside a host-frame performance window.

Driver/DMA descriptors, synchronization and necessary interrupt state keep the
ESP-IDF allocator's required capabilities. Firmware XIP also occupies PSRAM;
chip capacity, free heap and largest block are different values. Read-only Iris
RPC service 0x1001 method2 reports these plus actual source/USB dimensions,
frame counters, JPEG length, generation and error state. Method3 accepts one byte: 0 uses the default
asynchronous preview; 1 enables the same processor inline for controlled
same-boot comparisons. The mode changes only between jobs.

USB receives only bounded payload copies, so an asynchronous withdrawal cannot
leave an endpoint holding a MMAP pointer. Its completion callback publishes a
release flag and returns; only the capture task calls QBUF. Both an in-flight
and newest repeating picture can be loaned. Failed QBUF/deinit retains the frame
and handle for retry. A stale-generation rejection returns through the same
callback and is never returned twice by the producer. Preparation uses a
sequence-numbered mailbox; the USB owner waits boundedly while detached.

Motion/color choices, light and local mirror live in More. Mirror affects the
local preview only; the full native host frame keeps the sensor's orientation.
No-camera cards are precompressed baseline JPEGs at each negotiated size, never
VGA bytes mislabeled as HD. Actual sensor throughput, host application format
selection and physical hotplug still require hardware verification.
