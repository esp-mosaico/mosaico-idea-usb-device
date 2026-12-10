# Native USB checks

`sh components/usbx/tests/test.sh --storage` runs only the production MSC
callbacks and descriptors with ASan/UBSan. It covers retained bytes after
close/reopen, partial-sector I/O and overflow bounds, failed write/sync handling
before success, host eject and removal locks, reset, and HS/FS endpoint sizes.
The full runner includes this check. NAND image failures and preservation are
separately covered by `python3 components/usbd_storage/tests/test_image.py`.
These checks do not replace real host FAT mounting, copying and playback.

Run `components/usbx/tests/test.sh` from the project. It compiles the production
descriptors, camera callbacks and USB switch transaction against the pinned
TinyUSB headers with endpoint, clock, PHY and queue spies. It uses ASan/UBSan;
`CC` can select a modern Clang (the runner prefers Homebrew LLVM when available).
Outputs stay in `build-test/uvc-hd/`.

The checks cover native/VGA/Sign descriptors, sensor-specific capability bounds,
commit indices, generations and commit-only IDs, full 200 KB payload bytes,
continuation payload progress versus initial queueing and empty late callbacks,
single-payload completion, read-only guarded
padding, exactly-once loan return on replacement/reset/withdrawal, late callbacks,
detached prepare/forced refresh ordering, staged initialization failure cleanup,
repeat/concurrent init, retained PHY ownership on cleanup failure, and queue-full
mode rejection without state publication. These are host contract checks;
they do not exercise a real USB controller, camera sensor or desktop UVC driver.

The endpoint spy mirrors the pinned TinyUSB's synchronous offset-zero prepare
inside `tud_video_n_frame_xfer`, before the initial endpoint queue. A negative
control restores offset-zero freshness and must fail the initial-queue assertion.

The real pinned TinyUSB payload builder also runs across 50 frame-size and
payload-limit combinations. It checks exact bytes, complete-size bulk payloads,
EOF on the final data-bearing payload (including a full final payload), and
image bytes which resemble UVC headers. This verifies the sender contract used
by computer hosts and the Mosaico host receiver; it does not substitute for a
USB-controller test.

DISPLAY touch transport: `components/usbx/tests/display_test.sh` checks deferred delivery during continuous video, move coalescing, button edges, HID completion and stalled-host cancellation, with ASan/UBSan and an idle-starvation negative control. No hardware access.

Audio: `sh components/usbx/tests/audio_test.sh` checks AUDIO as UAC1 under its new
PID 0x82a5 and DISPLAY as UAC2 under PID 0x2986. The DISPLAY audio descriptor is
compared with the 0.3.44 baseline: only five Feature Unit control-mask bytes
change, removing unsupported per-channel levels and microphone gain. The codec
path retains master speaker volume plus separate speaker/microphone mute.
The explicit legacy B1 AUDIO configuration is compared byte-for-byte with
0.3.46; the complete 302-byte DISPLAY configuration stays identical. AUDIO
defaults to 1 ms/196 B maximum. Only the two data endpoints' MPS and bInterval
bytes differ from legacy B1. Both builds reserve the same 196-byte maximum
endpoint buffers. Independent default assertions require interval4, while the
legacy test explicitly overrides interval1.

The audio checks compile the actual production request callbacks and verify
their applied volume/codec calls and PCM mute flags. They cover both versions'
requests, UAC2 clock CUR/RANGE/valid and fixed-rate SET, two-stage RANGE reads,
rejected wrong interfaces/channels/gain, and endpoint rates only in UAC1. The
actual TinyUSB feedback sender is checked at HS/FS for both versions, including
the unmodified UAC1 HS bug as a negative control. These native checks do not
verify Windows/macOS driver behavior or replace real playback/recording.
`test_audio_service.py` compiles the full pinned TinyUSB audio class, parses
each actual mode's format/endpoint descriptors, and calls its real packet-size
and FIFO-feedback setup functions with PORT's production feedback callback.
The data endpoints produce 20/24/28 B at 125 us or 188/192/196 B at 1 ms, while
HS feedback stays four-byte 16.16 at six samples per microframe, polled each
millisecond. DCD scheduling is separately tested by `test_dwc2_iso.py`, retaining
its 14 negative controls, and IRQ allocation by `test_dwc2_irq.py`, retaining
default IRQ3, explicit legacy IRQ1, other-controller and five negative cases.
Physical startup counters and final camera/HID/mode-switch acceptance remain
separate from these native checks.

`python3 components/usbx/tests/test_dwc2_iso_scope.py` compiles current production
configurations for all five modes and legacy B1 AUDIO, then feeds their endpoint
bytes to actual DCD functions in the S31 sixteen-endpoint native model. It covers
feedback exclusion, data OUT/IN and all sync encodings. Guard rollback must
reproduce EP82 private timeout/FAILED0 requeue; forcing data ineligible must fail.
Outputs stay in `build-test/dwc2-iso-scope/`; no frozen firmware inputs are needed.

`python3 components/usbx/tests/test_bus_reset.py` checks the genuine reset hook,
queue/class/FIFO ordering and microphone epoch interleavings against the current
pinned TinyUSB sources and production patchers. Outputs stay in
`build-test/bus-reset/`.

`python3 components/usbx/tests/runtime/test_audio_runtime.py` covers production
mailbox and log-counter interleavings with negative controls, using ASan/UBSan.
Outputs stay in `build-test/audio-runtime/`. These native checks do not exercise
the physical USB controller or codec.
