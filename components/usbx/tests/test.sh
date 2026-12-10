#!/bin/sh
# Native USB class spies only; no board or USB writes.
set -eu
STORAGE_ONLY=false
if [ "${1:-}" = "--storage" ]; then STORAGE_ONLY=true; fi
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$ROOT"
OUT=build-test/uvc-hd
mkdir -p "$OUT"
if [ -z "${CC:-}" ] && [ -x /opt/homebrew/opt/llvm/bin/clang ]; then
  CC=/opt/homebrew/opt/llvm/bin/clang
fi
set --
if [ "$(uname -s)" = Darwin ]; then
  set -- -isysroot "${SDKROOT:-$(xcrun --show-sdk-path)}"
fi

${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
  -DportENTER_CRITICAL_SAFE=taskENTER_CRITICAL -DportEXIT_CRITICAL_SAFE=taskEXIT_CRITICAL \
  "$@" -fsanitize=address,undefined -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
  '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
  -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
  -Imanaged_components/espressif__tinyusb/src \
  components/usbx/usbx_storage.c components/usbx/usbx_desc.c components/usbx/tests/storage_host.c \
  -o "$OUT/storage-host"
"$OUT/storage-host"
if "$STORAGE_ONLY"; then exit 0; fi

compile_video() {
  SOURCE=$1
  BINARY=$2
  shift 2
  ${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
    "$@" \
    -fsanitize=address,undefined -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
    '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
    -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
    -Imanaged_components/espressif__tinyusb/src \
    "$SOURCE" components/usbx/usbx_desc.c components/usbx/tests/video_host.c \
    -o "$BINARY"
}
compile_video components/usbx/usbx_video.c "$OUT/video-host" "$@"
"$OUT/video-host"

# Restore the previous bug only in an ignored build artifact. Queueing an idle
# seed must fail the same production-callback journey, before any host read.
sed 's/n \&\& rq->offset > 0 \&\& c->sending.generation/n \&\& c->sending.generation/' \
  components/usbx/usbx_video.c > "$OUT/video-initial-queue-control.c"
if cmp -s components/usbx/usbx_video.c "$OUT/video-initial-queue-control.c"; then
  echo "FAIL initial-queue negative control was not applied" >&2
  exit 1
fi
compile_video "$OUT/video-initial-queue-control.c" "$OUT/video-initial-queue-control" "$@"
if "$OUT/video-initial-queue-control" > "$OUT/initial-queue-negative-control.log" 2>&1; then
  echo "FAIL initial-queue negative control was not detected" >&2
  exit 1
fi
if ! grep -Fq 'initial payload queue must not count as host activity' "$OUT/initial-queue-negative-control.log"; then
  cat "$OUT/initial-queue-negative-control.log" >&2
  echo "FAIL negative control failed outside the initial-queue assertion" >&2
  exit 1
fi
echo "PASS initial-queue false-activity negative control"

${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
  "$@" -fsanitize=address,undefined -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
  '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
  -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
  -Imanaged_components/espressif__tinyusb/src \
  components/usbx/usbx_video.c components/usbx/usbx_desc.c components/usbx/tests/core_host.c \
  -DPORT_USB_FULL_REINIT=0 -DUSBX_HOST_REAL_IO=1 \
  -o "$OUT/core-host"
"$OUT/core-host"

# Test the generated production class, including descriptor probe defaults.
# Its bulk payloads may fill the negotiated limit without a USB short packet;
# the final EOF header carries image data rather than a separate empty trailer.
python3 - "$OUT/video_device.c" <<'PY'
import pathlib
import re
import sys

source = pathlib.Path('managed_components/espressif__tinyusb/src/class/video/video_device.c').read_text()
source, count = re.subn(
    r'static bool _init_vs_configuration\(videod_streaming_interface_t \*stm\) \{[^}]*\}',
    '#include "usbx_uvc_defaults.inc"', source)
if count != 1:
    raise SystemExit('TinyUSB UVC probe initialization patch context did not match exactly once')
pathlib.Path(sys.argv[1]).write_text(source)
PY
if [ "$(uname -s)" = Darwin ]; then
  STRIP_UNUSED=-Wl,-dead_strip
else
  STRIP_UNUSED=-Wl,--gc-sections
fi
${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
  "$@" -fsanitize=address,undefined -ffunction-sections -fdata-sections \
  -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
  '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
  "-DUSBX_VIDEO_SOURCE=\"$ROOT/$OUT/video_device.c\"" \
  -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
  -Imanaged_components/espressif__tinyusb/src/class/video \
  -Imanaged_components/espressif__tinyusb/src \
  components/usbx/tests/video_packets_host.c components/usbx/usbx_desc.c \
  "$STRIP_UNUSED" -o "$OUT/video-packets-host"
"$OUT/video-packets-host"
