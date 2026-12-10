# USB mode lifecycle

`PORT_USB_FULL_REINIT=1` is the source default. The matched
`-DPORT_USB_FULL_REINIT=0` build keeps the previous disconnect-only transaction.
Both use HS4/MPS196 and S31 IRQ3. The ordinary control
profile is UART; `PORT_IRIS_CONTROL=tcp` selects the existing Wi-Fi TCP
profile. Neither control profile shares the product's TinyUSB instance.

Only the pinned USB worker performs a transition. It closes and clears a fixed
four-job application mailbox, sets the active descriptor mode offline, and stops
old audio/HID/display/video/network producers. External NET and DISPLAY callers
publish under the same short mailbox lock and never hold a TinyUSB queue handle
or wait for its capacity. The worker executes at most four jobs per normal loop,
with the lock released before a callback. Existing TinyUSB event budget8 is
unchanged. HID/video stack calls already belong to this worker. Mic captures a
session epoch before each codec read and checks enabled/active/epoch under its
existing lock before obtaining a TinyUSB FIFO; disable, bus reset and mic ALT
close/open advance the epoch. Codec/GPIO/APLL resources are retained.

An early `BUS_RESET` audio gate guards the disconnect/reinit transaction.
Pinned TinyUSB queues the event and then calls `tud_event_hook_cb`; a genuine
S31 ENUMDNE IRQ and the USB worker both run on core0. The strong hook calls the
existing short, ISR-safe audio reset before that worker can reset the class
FIFO. It performs no HAL, TinyUSB, logging or queue operation. The app lock
finishes any in-flight mic FIFO write, then closes active flags and advances
the epoch so a pending codec read cannot enter a newly opened session. Events
for another port or of another type do nothing. This same-core IRQ ordering
does not promise safety for arbitrary events injected by a task on another
core. The real bus-reset race has not been reproduced on hardware and is not
identified as the cause of the historical OUT failure.

The worker disconnects, disables its own IRQ, holds detached300ms without
processing old USB control events, then uses public deinit/init on the same
rhport/device/HS configuration. IRQ-disable failure is handled before waiting.
A SHA-guarded private DWC2/common copy restores documented S31 retained
PCGCCTL.STOPPCLK/GATEHCLK before PHY/reset. Lifecycle reset and init-time FIFO
waits have10ms bounds per stage. The private backend records the first failure
so public deinit can still release software queue/mutex resources. The worker
checks that status and IRQ ownership, attempts the previous mode once, and
otherwise remains disconnected awaiting an explicit user request. It does not
retry automatically. Partial init has direct tud_deinit cleanup if the public
role is not yet valid. The private DCD does not auto-connect at init: producers
and descriptors become ready before the explicit connection.

This avoids dispatching a queued old SET_CONFIGURATION/SET_INTERFACE/STALL during
teardown, where pinned legacy endpoint handlers contain unbounded hardware waits.
Those ordinary steady-state handlers are unchanged. This is not a claim that all
possible USB task/hardware stalls are now bounded. Mailbox wake latency can be up
to the existing normal USB polling interval when its event queue was empty.

Native validation uses actual transition/mic/helper functions. The negative old
control pump executes the pinned SET_CONFIGURATION case with cfg1→0 and its
original unbounded FIFO flush; a one-second test sentinel detects that restored
stall. Other controls restore queue admission, failed half-init cleanup,
unbounded rollback attempts, reset ordering/failure handling and stale mic data.
S31 objects and full UART binaries are additional gates; native timing models do
not establish physical reset/clock behavior.

The prior post-NCM audio failure remains independently preserved. This candidate
addresses stack lifecycle and cross-session stale-chunk risks; even a successful
hardware comparison would not identify an exact silicon-level cause. Final paired
cold-NCM and sustained hardware acceptance is pending.
