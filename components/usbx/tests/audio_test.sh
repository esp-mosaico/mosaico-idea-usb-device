#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
OUT=build-test/audio-uac1
mkdir -p "$OUT"
python3 components/usbx/tests/extract_audio_callbacks.py "$OUT/audio_callbacks.inc"
if [ -z "${CC:-}" ] && [ -x /opt/homebrew/opt/llvm/bin/clang ]; then
  CC=/opt/homebrew/opt/llvm/bin/clang
fi
export CC
set --
if [ "$(uname -s)" = Darwin ]; then
  set -- -isysroot "${SDKROOT:-$(xcrun --show-sdk-path)}"
fi
compile_audio() {
  AUDIO_LABEL=$1
  shift
  ${CC:-cc} -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter "$@" \
  -fsanitize=address,undefined -DTUP_DCD_ENDPOINT_MAX=8 -DCFG_TUSB_MCU=OPT_MCU_NONE \
  '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"' \
  -Icomponents/usbx/tests/stubs -Icomponents/usbx/include -Icomponents/usbx -Icomponents/usbx/tusb \
  -I"$OUT" \
  -Imanaged_components/espressif__tinyusb/src \
  components/usbx/usbx_audio_control.c components/usbx/usbx_desc.c components/usbx/tests/audio_host.c \
  -o "$OUT/audio-host-$AUDIO_LABEL"
  "$OUT/audio-host-$AUDIO_LABEL"
}
compile_audio default "$@" -DTEST_EXPECT_UAC1_INTERVAL=4
compile_audio legacy-b1 "$@" -DUAC1_HS_STREAM_INTERVAL=1 -DTEST_EXPECT_UAC1_INTERVAL=1
python3 components/usbx/tests/test_audio_feedback.py
python3 components/usbx/tests/test_audio_service.py
