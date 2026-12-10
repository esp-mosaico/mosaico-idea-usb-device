#!/usr/bin/env bash
# Native lifecycle regression, with mouse posting and preferences mocked.
set -euo pipefail
cd "$(dirname "$0")"
USB=$(brew --prefix libusb)
OUT=../../build-host/port-display-lifecycle
mkdir -p ../../build-host
SOURCE_OPT="-DPORT_DISPLAY_SOURCE=\"${1:-../PortDisplay.m}\""
clang -fobjc-arc -O1 -g -Wall -Werror -mmacosx-version-min=11.0 \
    -I"$USB/include/libusb-1.0" "$SOURCE_OPT" "-DPORT_TEST_BASELINE=${2:-0}" tests/lifecycle.m "$USB/lib/libusb-1.0.a" \
    -framework Cocoa -framework IOSurface -framework IOKit -framework Security \
    -framework ApplicationServices -Wl,-w -o "$OUT"
"$OUT"
PIX=../../build-host/port-display-pixels
clang -std=c11 -O2 -Wall -Wextra -Werror tests/pixels.c -o "$PIX"
"$PIX"
if "$PIX" --baseline > ../../build-host/port-display-pixels-negative.log 2>&1; then
    echo "FAIL: gradient checks accepted direct RGB565 truncation"
    exit 1
else
    [[ $? == 1 ]]
fi
echo "PASS: direct-truncation negative control rejected"

QUALITY=../../build-host/port-display-quality
SAN_CC=${CC:-clang}
if [[ -z ${CC:-} && -x /opt/homebrew/opt/llvm/bin/clang ]]; then
    SAN_CC=/opt/homebrew/opt/llvm/bin/clang
fi
"$SAN_CC" -isysroot "$(xcrun --show-sdk-path)" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/quality.c -o "$QUALITY"
"$QUALITY"

"$SAN_CC" -isysroot "$(xcrun --show-sdk-path)" -std=c11 -O2 -Wall -Wextra -Werror \
    -DPORT_QUALITY_UNIFORM tests/quality.c -o "$QUALITY-negative"
if "$QUALITY-negative" > ../../build-host/port-display-quality-negative.log 2>&1; then
    echo "FAIL: edge checks accepted uniform dithering"
    exit 1
else
    [[ $? == 1 ]]
fi
echo "PASS: uniform-dither edge negative control rejected"
