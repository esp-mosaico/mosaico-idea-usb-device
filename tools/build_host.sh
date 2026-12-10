#!/bin/sh
# Build the host preview library (the device UI core + fake model) with the
# system C compiler. Output: build-host/libusbd_preview.{dylib,so}
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
UI="$ROOT/components/usbd_ui"
TYPES="$ROOT/components/usbd_types/include"
OUT=${PORT_HOST_OUT:-"$ROOT/build-host"}
VIBE_UI="$UI/vendor/vibe_vui"
mkdir -p "$OUT"
"${PORT_HOST_PYTHON:-python3}" "$VIBE_UI/embed_assets.py" "$VIBE_UI/light/vui_assets.bin" "$OUT/vibe_assets.c"
"${PORT_HOST_PYTHON:-python3}" "$ROOT/tools/prepare_vui_capacity.py" \
    --source "$VIBE_UI/light/vui.c" --assets "$VIBE_UI/light/vui_assets.bin" \
    --capacity-header "$TYPES/usbd_types.h" \
    --output "$OUT/usbd_vui_core.inc"
case "$(uname -s)" in
Darwin) LIB="$OUT/libusbd_preview.dylib" ;;
*) LIB="$OUT/libusbd_preview.so" ;;
esac
"${CC:-cc}" -std=c11 -O2 -g -shared -fPIC -Wall -Wextra -Werror -Wno-unused-parameter \
    ${PORT_HOST_CFLAGS:-} \
    -I"$TYPES" -I"$UI/include" -I"$UI/generated" -I"$UI/src" -I"$OUT" \
    -I"$VIBE_UI/include" -I"$VIBE_UI/private" -I"$VIBE_UI/light" \
    "$UI"/src/*.c "$UI"/generated/*.c "$UI/host/preview_lib.c" \
    "$VIBE_UI/light/vui_decode.c" "$OUT/vibe_assets.c" \
    -lz -lm -o "$LIB"
echo "$LIB"
