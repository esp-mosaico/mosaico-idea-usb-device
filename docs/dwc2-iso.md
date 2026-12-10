# Pinned DWC2 ISO and IRQ defaults

PORT defaults to AUDIO **1 ms/192 B nominal, 196 B maximum** and S31
DEVICE **IRQ level 3**.

Explicit legacy controls remain available:
`EXTRA_CFLAGS='-DUAC1_HS_STREAM_INTERVAL=1 -DPORT_DWC2_IRQ_LEVEL3=0'` restores
125 us/28 B and LOWMED (level 1 on the pinned S31 allocator). The ordinary
build script reconfigures every invocation, so removing those ENV overrides
restores HS4/IRQ3 even in a retained build directory. UART is the normal
control profile; `PORT_IRIS_CONTROL=tcp` selects the existing TCP profile.

The actual project configuration uses DWC2 **Slave/RXFLVL**, not DMA. PTI is
DMA-only and is not enabled. CMake generates private DCD/common/platform copies
after checking all original SHA256 values; managed TinyUSB and ESP-IDF are not
edited. The platform default changes only the S31 DEVICE allocation priority;
other controller/role paths and IRAM flags are retained. Initialization records
actual CPU/intno/priority/flags once outside ISR, checking the owning CPU before
reading its CPU-local priority. Level 3 remains masked by FreeRTOS critical
sections and cache-off handling. The private scheduler applies only to HS ISO **data** endpoints
with bInterval 2..4 (2..8 microframes). B1, Full Speed, feedback endpoints,
DISPLAY's UAC2 data/feedback, and bulk retain the original transfer path.
The generator also avoids a negative shift for non-periodic bInterval=0.

An unknown service phase is probed across all interval residues. A request is
armed only one microframe before its target. OUT phase is committed from the
existing legitimate RX_DATA FIFO word only after that request completes;
IN uses its armed service target. A late interrupt never supplies packet time.
A missed preparation/service reports FAILED/0, discarding only the missed IN
FIFO reservation. It does not replay old PCM. Three consecutive misses release
the phase lock, allowing a host schedule to restart without an ALT change.

Abort is asynchronous: OUT owns global NAK until endpoint-disable confirmation;
IN waits for NAK effective, endpoint disabled, then AHB idle and an available
GRSTCTL before flushing. SOF polling never spins on hardware. Completion wins
over simultaneous deadline processing, and request state is released before
TinyUSB's synchronous audio ISR callback can queue another request. Reset,
disconnect, close-all, disable and activation discard pending/phase state.

Run `python3 components/usbx/tests/test_dwc2_iso.py` for ASan/UBSan tests of
the actual patched DCD control functions and actual scheduler fragment. The
tests cover all eight phases, late IRQs, 14-bit wrap, delayed first data,
same-ALT pause/phase change, callback reentry, NAK/disable/flush ordering,
FIFO reservations, SOF ownership, ZLP, and default-path exclusions. Negative
controls restore the corresponding faulty behavior. MMIO is emulated: these
tests cannot prove S31 FN units or hardware handshake timing.

Register contracts were checked against the pinned ESP-IDF S31
`components/soc/esp32s31/register/soc/usb_otghs_reg.h` (GRXSTSP.FN, DSTS,
SNAK/NAK-effective, global OUT NAK, EPDISD and GRSTCTL). Upstream references:
[TinyUSB ISO interval discussion](https://github.com/hathach/tinyusb/pull/3275),
[Linux missed-service correction](https://github.com/torvalds/linux/commit/91bb163e1e4f88092f50dfaa5a816b658753e4b2),
[Zephyr DWC2 driver](https://github.com/zephyrproject-rtos/zephyr/blob/main/drivers/usb/udc/udc_dwc2.c).

## UAC1 feedback scope

AUDIO's EP82 feedback descriptor has NO_SYNC attributes 0x01, MPS4 and interval4.
It must stay outside the private data scheduler, as TinyUSB immediately requeues
its completions. Eligibility requires data usage and a sync encoding other than
NO_SYNC; EP01/81 asynchronous data attributes 0x05 remain eligible. Full Speed,
B1, bulk, interrupt and usage1 feedback retain the pinned path.

Run `python3 components/usbx/tests/test_dwc2_iso_scope.py` for the descriptor scope
check. It compiles the current production descriptors for all five modes and
legacy B1 AUDIO, then feeds their endpoint bytes to actual DCD activation in the
S31 sixteen-endpoint native model. It checks unpolled feedback, data OUT/IN and
all sync encodings. Guard rollback must reproduce EP82 private timeout/FAILED0
requeue; forcing data ineligible must also fail. Output stays in
`build-test/dwc2-iso-scope/`. No frozen firmware image or pyelftools is required.
