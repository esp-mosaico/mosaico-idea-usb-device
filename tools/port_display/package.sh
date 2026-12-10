#!/usr/bin/env bash
# Package "PORT Display.app" into distributable macOS .dmg + .zip archives with SHA256SUMS.
#
# Usage:
#   tools/port_display/package.sh [options]
#
# Options:
#   --out DIR             Output directory (default: ../../dist)
#   --arch MODE           native | arm64 | x86_64 | universal (default: native)
#   --libusb-prefix DIR   Prefix containing include/libusb-1.0 and lib/libusb-1.0.a
#   --libusb-lib PATH     Explicit path to libusb-1.0.a (overrides prefix/lib)
#   --sign MODE           adhoc | developer-id | local (default: ${SIGN_MODE:-adhoc})
#   --version VER         Version label for archive filenames (default: CFBundleShortVersionString)
#
# Environment variables for --sign developer-id:
#   APPLE_SIGN_IDENTITY   Required. e.g. "Developer ID Application: Example Corp (TEAMID)"
#   APPLE_NOTARY_PROFILE  Optional. Keychain profile configured with `xcrun notarytool store-credentials`
#   APPLE_API_KEY_PATH    Optional. App Store Connect API .p8 key path (used with APPLE_API_KEY_ID & APPLE_API_ISSUER_ID)
#   APPLE_API_KEY_ID      Optional. App Store Connect API key ID
#   APPLE_API_ISSUER_ID   Optional. App Store Connect issuer UUID
set -euo pipefail

CALLER_PWD="$(pwd)"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

resolve_from_caller() {
    local p="$1"
    if [[ "$p" == /* ]]; then
        printf '%s\n' "$p"
    else
        printf '%s/%s\n' "$CALLER_PWD" "$p"
    fi
}

OUT="${OUT:-$SCRIPT_DIR/../../dist}"
ARCH_MODE="native"
LIBUSB_PREFIX="${LIBUSB_PREFIX:-}"
LIBUSB_LIB="${LIBUSB_LIB:-}"
SIGN_MODE="${SIGN_MODE:-adhoc}"
VERSION=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --out) OUT="$(resolve_from_caller "$2")"; shift 2 ;;
        --arch) ARCH_MODE="$2"; shift 2 ;;
        --libusb-prefix) LIBUSB_PREFIX="$(resolve_from_caller "$2")"; shift 2 ;;
        --libusb-lib) LIBUSB_LIB="$(resolve_from_caller "$2")"; shift 2 ;;
        --sign) SIGN_MODE="$2"; shift 2 ;;
        --version) VERSION="$2"; shift 2 ;;
        -h|--help)
            sed -n '2,23p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [[ -z "$VERSION" ]]; then
    VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' Info.plist)"
fi

if [[ -z "$LIBUSB_PREFIX" ]]; then
    LIBUSB_PREFIX="$(brew --prefix libusb 2>/dev/null || echo /opt/homebrew)"
fi
if [[ -z "$LIBUSB_LIB" ]]; then
    LIBUSB_LIB="$LIBUSB_PREFIX/lib/libusb-1.0.a"
fi
LIBUSB_INC="$LIBUSB_PREFIX/include/libusb-1.0"

if [[ ! -f "$LIBUSB_LIB" ]]; then
    echo "Static libusb archive not found: $LIBUSB_LIB" >&2
    echo "Install Homebrew libusb or pass --libusb-prefix / --libusb-lib." >&2
    exit 3
fi
if [[ ! -f "$LIBUSB_INC/libusb.h" ]]; then
    echo "libusb header not found under: $LIBUSB_INC" >&2
    exit 3
fi

HAVE_ARCHS="$(lipo -archs "$LIBUSB_LIB")"
ARCH_FLAGS=()
case "$ARCH_MODE" in
    native)
        ARCH_LABEL="$(uname -m)"
        ARCH_FLAGS=(-arch "$ARCH_LABEL")
        ;;
    arm64|x86_64)
        ARCH_LABEL="$ARCH_MODE"
        ARCH_FLAGS=(-arch "$ARCH_MODE")
        ;;
    universal)
        ARCH_LABEL="universal"
        ARCH_FLAGS=(-arch arm64 -arch x86_64)
        ;;
    *)
        echo "Invalid --arch: $ARCH_MODE (expected native, arm64, x86_64, or universal)" >&2
        exit 2
        ;;
esac

for req in "${ARCH_FLAGS[@]}"; do
    [[ "$req" == "-arch" ]] && continue
    if [[ " $HAVE_ARCHS " != *" $req "* ]]; then
        echo "libusb archive $LIBUSB_LIB has archs [$HAVE_ARCHS], missing required arch: $req" >&2
        exit 4
    fi
done

mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/port-display-pkg.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

APP="$WORK/PORT Display.app"
BIN="$APP/Contents/MacOS/PORT Display"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"

clang -fobjc-arc -O2 -Wall -Werror -mmacosx-version-min=11.0 \
    "${ARCH_FLAGS[@]}" \
    -I"$LIBUSB_INC" PortDisplay.m "$LIBUSB_LIB" \
    -framework Cocoa -framework IOSurface -framework IOKit -framework Security \
    -framework ApplicationServices -Wl,-w \
    -o "$BIN"
cp Info.plist "$APP/Contents/Info.plist"
cp "$SCRIPT_DIR/../../LICENSE" "$APP/Contents/Resources/LICENSE"
cp "$SCRIPT_DIR/../../THIRD_PARTY_LICENSES.md" "$APP/Contents/Resources/THIRD_PARTY_LICENSES.md"

# Fail closed if any non-system dynamic library (e.g. Homebrew) was linked.
# Actual dylib lines are tab-indented; Mach-O slice headers (for universal binaries) are not.
NON_SYS_DYLIBS="$(otool -L "$BIN" | awk '/^\t/ {print $1}' | grep -Ev '^(/System/Library/|/usr/lib/)' || true)"
if [[ -n "$NON_SYS_DYLIBS" ]]; then
    echo "Unexpected non-system dynamic dependencies in $BIN:" >&2
    echo "$NON_SYS_DYLIBS" >&2
    exit 5
fi

notarize_artifact() {
    local target="$1"
    if [[ -n "${APPLE_NOTARY_PROFILE:-}" ]]; then
        xcrun notarytool submit "$target" --keychain-profile "$APPLE_NOTARY_PROFILE" --wait
        return 0
    fi
    if [[ -n "${APPLE_API_KEY_PATH:-}" && -n "${APPLE_API_KEY_ID:-}" && -n "${APPLE_API_ISSUER_ID:-}" ]]; then
        xcrun notarytool submit "$target" \
            --key "$APPLE_API_KEY_PATH" \
            --key-id "$APPLE_API_KEY_ID" \
            --issuer "$APPLE_API_ISSUER_ID" \
            --wait
        return 0
    fi
    return 1
}

NOTARIZED=false
case "$SIGN_MODE" in
    adhoc)
        codesign --force --sign - "$APP"
        ;;
    local)
        SIGN_DIR="${SIGN_DIR:-$HOME/Library/Application Support/esp-mosaico/port-display-signing}"
        KC="$SIGN_DIR/signing.keychain-db"
        if [[ ! -f "$KC" || ! -f "$SIGN_DIR/password" ]]; then
            echo "Local signing keychain missing ($KC). Run tools/port_display/build.sh once first." >&2
            exit 6
        fi
        security unlock-keychain -p "$(cat "$SIGN_DIR/password")" "$KC"
        ID="$(security find-identity -p codesigning "$KC" 2>/dev/null | awk '/"PORT Display Local Signing"/ {print $2; exit}')"
        [[ -n "$ID" ]] || { echo "Signing identity not found in $KC" >&2; exit 6; }
        ORIG=()
        while IFS= read -r k; do
            k=${k#*\"}
            ORIG+=("${k%\"*}")
        done < <(security list-keychains -d user)
        restore_kc() { security list-keychains -d user -s "${ORIG[@]}"; }
        trap 'restore_kc; rm -rf "$WORK"' EXIT
        security list-keychains -d user -s "${ORIG[@]}" "$KC"
        codesign --force --sign "$ID" "$APP"
        restore_kc
        trap 'rm -rf "$WORK"' EXIT
        ;;
    developer-id)
        if [[ -z "${APPLE_SIGN_IDENTITY:-}" ]]; then
            echo "APPLE_SIGN_IDENTITY is required when --sign developer-id is used." >&2
            exit 6
        fi
        codesign --force --deep --options runtime --timestamp --sign "$APPLE_SIGN_IDENTITY" "$APP"
        ;;
    *)
        echo "Invalid --sign mode: $SIGN_MODE (expected adhoc, developer-id, or local)" >&2
        exit 2
        ;;
esac

codesign --verify --strict --verbose=2 "$APP"

BASE="PORT-Display-v${VERSION}-macOS-${ARCH_LABEL}"
ZIP_PATH="$OUT/${BASE}.zip"
DMG_PATH="$OUT/${BASE}.dmg"

rm -f "$ZIP_PATH" "$DMG_PATH"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ZIP_PATH"

if [[ "$SIGN_MODE" == "developer-id" ]]; then
    if notarize_artifact "$ZIP_PATH"; then
        xcrun stapler staple "$APP"
        rm -f "$ZIP_PATH"
        ditto -c -k --sequesterRsrc --keepParent "$APP" "$ZIP_PATH"
        NOTARIZED=true
    fi
fi

DMG_STAGE="$WORK/dmg-stage"
mkdir -p "$DMG_STAGE"
cp -R "$APP" "$DMG_STAGE/"
cp "$SCRIPT_DIR/../../THIRD_PARTY_LICENSES.md" "$DMG_STAGE/THIRD_PARTY_LICENSES.md"
ln -s /Applications "$DMG_STAGE/Applications"
hdiutil create -volname "PORT Display ${VERSION}" -srcfolder "$DMG_STAGE" -ov -format UDZO "$DMG_PATH" >/dev/null

if [[ "$SIGN_MODE" == "developer-id" ]]; then
    codesign --force --timestamp --sign "$APPLE_SIGN_IDENTITY" "$DMG_PATH"
    if [[ "$NOTARIZED" == true ]] && notarize_artifact "$DMG_PATH"; then
        xcrun stapler staple "$DMG_PATH"
    fi
fi

(
    cd "$OUT"
    shasum -a 256 "${BASE}.dmg" "${BASE}.zip" > SHA256SUMS.txt
)

echo "Packaged PORT Display v${VERSION} (${ARCH_LABEL}, sign=${SIGN_MODE}, notarized=${NOTARIZED}):"
echo "  Archs: $(lipo -archs "$BIN")"
echo "  DMG:   $DMG_PATH"
echo "  ZIP:   $ZIP_PATH"
echo "  SHA:   $OUT/SHA256SUMS.txt"
