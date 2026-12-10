# Local preview from the full sensor JPEG

`usbd_camera_jpeg_preview.c/.h` is a PORT adapter around the existing
`espressif__esp_new_jpeg` 1.0.2 dependency. The eight canonical factory algorithm
files remain unchanged. This adapter has no sensor, USB, UI, or hardware codec
ownership; one camera worker owns each context.

Call `usbd_camera_jpeg_preview_open()` once and provide a separate, stable
baseline JPEG plus a 16-byte-aligned, caller-owned 480 × 360 RGB565 output to
`usbd_camera_jpeg_preview_decode()`. The reported source dimensions must match
the actual SOF0 marker. The supported input is one interleaved 8-bit,
three-component baseline scan, 4:3, with both dimensions divisible by eight,
from 640 × 480 through 2048 × 1536, and at most 1 MiB. The complete frame must end
at its EOI marker. Progressive/multiple-scan JPEGs are rejected.
The allocation-free `usbd_camera_jpeg_preview_validate()` exposes the same
SOF0/EOI/geometry guard without opening a context or decoding pixels. Run it
before native UVC passthrough even when the local preview is hidden; this checks
capture framing and dimensions, not complete JPEG entropy correctness.

The context owns one 614400-byte VGA RGB565 scratch allocation in PSRAM, aligned
to 128 bytes for software decode and compatibility hardware encoding. No 3MP
RGB buffer is allocated. The codec scales to 640 × 480, with clipping and
rotation disabled. Its transformed header must report VGA and its authoritative
`jpeg_dec_get_outbuf_len()` result must be exactly 614400 bytes before pixel
processing begins. Its returned `out_size` must match before output is copied.
The adapter then crops VGA columns 140 through 499, rotates clockwise 270
degrees, and optionally mirrors horizontally in local display coordinates:

```text
local[y, x] = vga[x, 499 - y]
local_flipped[y, x] = vga[479 - x, 499 - y]
```

The explicit crop avoids relying on the codec clipper's origin. In the pinned
S31 archive, the clipper has no origin API and the scale-coordinate map starts
at zero. Using `scale=640x480, clipper=360x480, rotate=270` would therefore risk
showing the edge rather than the center. Disassembly and DWARF inspection used
for this decision are recorded under ignored `build-test/factory-camera/`.

After `ESP_OK`, `usbd_camera_jpeg_preview_vga()` exposes that same complete
640 × 480 scratch for a synchronous compatibility JPEG encode. It remains owned
by the context and is invalidated by the next decode attempt, reset, or close.
The getter returns NULL until a decode succeeds and after errors. Do not borrow
it asynchronously or use it as the decode destination. A separate caller output
keeps the display and factory vision result stable while the next decode runs.
The input JPEG is never modified, so the full native frame can go to the PC
without local crop, rotation, mirror, overlays, or re-encoding.

`reset()` closes/reopens codec state while retaining the PSRAM scratch, and
`close()` releases both. Output remains unchanged when decoding fails. The
context emits one successful first-frame diagnostic and at most one decode-error
diagnostic over its lifetime, including codec status, source dimensions, parsed
output dimensions, required and written bytes. PSRAM scratch allocation failure
is reported once per process and returns `ESP_ERR_NO_MEM`.

The prebuilt software codec also allocates its own row/maps/Huffman work state.
The project wraps only this pinned codec's allocation helpers to place that work
state in PSRAM, alongside the context and scratch. Generic heap allocation and
the hardware JPEG driver's DMA allocations are unchanged. First-decode
measurements should include both heaps' total and largest free blocks. Scratch
and context allocation failures must leave the application's capture/recovery
path usable.

Run the focused host gate from the PORT project root:

```sh
python3 components/usbd_camera/host/tests/test_jpeg_preview.py
```

It compiles with the pinned public codec header and ASan/UBSan. A codec stub
drives marker/length rejection, all truncated fixture lengths, 4096 malformed
inputs, exact capacity, alignment/overlap guards, every output pixel of center
crop/rotation/mirror, input/scratch/output ownership, allocation failure, reset,
and bounded diagnostics. Scratch and destination both have canaries. This gate
does **not** execute the RISC-V codec or prove JPEG color/decode behavior.

On S31, verify actual JPEG SOF dimensions and sampling, successful full VGA
decode, known color/position markers at the crop center, mirror orientation,
decode time and cadence, heap headroom, valid UVC passthrough, restart after
truncated capture, and synchronous VGA compatibility encode from the getter.
