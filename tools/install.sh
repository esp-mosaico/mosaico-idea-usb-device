#!/usr/bin/env bash
# Install build/ on the board through mosaico.py only: enter Vibe Mode over
# Wi-Fi (PORT owns the USB port), wait for Vibe Mode's USB link, system-update
# over it, then check the running firmware SHA over Wi-Fi.
#   tools/install.sh DEVICE_ID TCP_ENDPOINT USB_LOCATION     (build first: PORT_IRIS_CONTROL=tcp tools/build.sh)
#   tools/install.sh 4553...607e tcp:192.168.1.100:19772 1-1.2.2.2
set -uo pipefail
cd "$(dirname "$0")/.." || exit 1
if [ $# -ne 3 ]; then
    echo "usage: $0 DEVICE_ID TCP_ENDPOINT USB_LOCATION" >&2
    exit 2
fi
DEV=$1 TCP=$2 LOC=$3
# The installed firmware is checked over Wi-Fi, so build/ must be the TCP control profile.
if ! grep -q '^PORT_IRIS_CONTROL:STRING=tcp$' build/CMakeCache.txt 2>/dev/null; then
    echo "build/ is not a TCP control build; run PORT_IRIS_CONTROL=tcp tools/build.sh first" >&2
    exit 2
fi
IDF_PY_ENV=$HOME/.espressif/python_env/idf6.2_py3.14_env/bin
if [ -d "$IDF_PY_ENV" ]; then DEFAULT_PY=$IDF_PY_ENV/python; else DEFAULT_PY=python3; fi
PY=${PY:-$DEFAULT_PY}
# system-update rebuilds the bundle with $IDF_PATH, which the shell may point at another ESP-IDF.
export IDF_PATH=${PORT_IDF_PATH:-$HOME/.espressif/esp-idf-pinned-7b9}
M=${ESP_MOSAICO_VIBE:-../../src/esp-mosaico-vibe}/mosaico.py
VER=$(sed -n 's/^CONFIG_APP_PROJECT_VER="\(.*\)"/\1/p' sdkconfig.defaults)
WANT=$(shasum -a 256 build/usb_device.elf | cut -c1-64)
iris() { "$PY" "$M" --workspace . iris "$@"; }
usb_name() { # product name of the device at a locationID
    ioreg -p IOUSB -a -l -w0 | python3 -c '
import plistlib, sys
want = int(sys.argv[1])
def visit(node):
    if isinstance(node, dict):
        if node.get("locationID") == want and "USB Product Name" in node:
            print(node["USB Product Name"])
            return True
        for child in node.get("IORegistryEntryChildren", []):
            if visit(child):
                return True
    elif isinstance(node, list):
        for item in node:
            if visit(item):
                return True
    return False
visit(plistlib.loads(sys.stdin.buffer.read()))
' "$1"
}
loc_id() { # 1-1.2 -> locationID decimal (bus in the top byte, one hub port per nibble)
    local bus=${LOC%%-*} rest=${LOC#*-} id=0 shift=20
    id=$((10#$bus << 24))
    for p in ${rest//./ }; do id=$((id | (10#$p << shift))); shift=$((shift - 4)); done
    echo $id
}
LOCID=$(loc_id)

echo "install $VER ($WANT) on $DEV"
# Core dumps only decode against the exact ELF that crashed; the last five are kept.
T=build-test/install
mkdir -p build-test/elf "$T" && cp build/usb_device.elf "build-test/elf/usb_device-$VER-${WANT:0:12}.elf"
ls -t build-test/elf/*.elf | tail -n +6 | xargs rm -f
vibe=0
enter_pid=""
cleanup_enter() {
    if [ -n "$enter_pid" ] && kill -0 "$enter_pid" 2>/dev/null; then
        kill "$enter_pid" 2>/dev/null || true
        wait "$enter_pid" 2>/dev/null || true
    fi
}
trap cleanup_enter EXIT
case "$(usb_name "$LOCID")" in
*Vibe*) vibe=1; echo "already in Vibe Mode on USB $LOC" ;; # entered on the board itself
*)
    iris test enter-recovery --project . --device-id "$DEV" --endpoint "$TCP" --timeout 60 > "$T/enter-vibe-$VER.log" 2>&1 &
    enter_pid=$!
    for _ in $(seq 1 60); do
        sleep 2
        case "$(usb_name "$LOCID")" in *Vibe*) vibe=1; break ;; esac
    done
    cleanup_enter
    enter_pid=""
    ;;
esac
[ $vibe = 1 ] || { echo "board did not reach Vibe Mode on USB $LOC"; exit 3; }
# Right after the reboot the Gateway can still hold the old Wi-Fi connection
# and refuses the USB endpoint (selection_error, nothing written): retry while
# Vibe Mode is on USB.
for try in 1 2 3 4 5 6; do
    iris system-update --project . --device-id "$DEV" --endpoint "usb:location=$LOC:1.0" --timeout 1800 --json \
        > "$T/system-update-$VER.log" 2>&1
    rc=$?
    grep -q '"error": "selection_error"' "$T/system-update-$VER.log" || break
    case "$(usb_name "$LOCID")" in *Vibe*) ;; *) break ;; esac
    echo "system-update attempt $try: Gateway still on the old connection, retrying"
    sleep 5
done
echo "system-update rc=$rc $(grep -o '"status": "[a-z_]*"' "$T/system-update-$VER.log" | tail -1)"
[ "$rc" -eq 0 ] || { echo "system-update failed (rc=$rc); see $T/system-update-$VER.log" >&2; exit "$rc"; }
for _ in $(seq 1 20); do
    sleep 4
    iris device-status --project . --device-id "$DEV" --endpoint "$TCP" --json > "$T/status-after-$VER.json" 2>/dev/null || continue
    got=$(grep -o '"firmware_sha256": "[0-9a-f]*"' "$T/status-after-$VER.json" | head -1 | grep -o '[0-9a-f]\{64\}')
    [ -n "$got" ] && break
done
if [ "${got:-}" = "$WANT" ]; then echo "running $VER, SHA matches"; else echo "running SHA ${got:-unknown} != $WANT"; exit 4; fi
