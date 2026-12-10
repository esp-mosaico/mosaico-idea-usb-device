#!/bin/sh
# Only the DISPLAY transport; no USB or board access.
set -eu
cd "$(dirname "$0")/../../.."
OUT=build-test/display-touch
mkdir -p "$OUT"
if [ -z "${CC:-}" ] && [ -x /opt/homebrew/opt/llvm/bin/clang ]; then
  CC=/opt/homebrew/opt/llvm/bin/clang
fi
set --
if [ "$(uname -s)" = Darwin ]; then
  set -- -isysroot "${SDKROOT:-$(xcrun --show-sdk-path)}"
fi
compile() {
  ${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=address,undefined -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
    '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
    -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
    -Imanaged_components/espressif__tinyusb/src "$@" components/usbx/tests/display_host.c -o "$OUT/display-host"
}
compile "$@"
"$OUT/display-host"
sed 's/if (!usbx_defer(touch_wake, NULL)) atomic_store(\&d.touch_kick, false);/(void)touch_wake;/' components/usbx/usbx_display.c > "$OUT/idle-control.c"
compile "$@" "-DUSBX_DISPLAY_SOURCE=\"$(pwd)/$OUT/idle-control.c\""
if "$OUT/display-host" > "$OUT/idle-negative.log" 2>&1; then
  echo 'FAIL: touch test accepted waiting for USB idle'; exit 1
fi
if ! rg -q 'busy USB must receive one deferred touch wake' "$OUT/idle-negative.log"; then
  cat "$OUT/idle-negative.log";exit 1
fi
echo 'PASS: USB-idle starvation negative control rejected'
