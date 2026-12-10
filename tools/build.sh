#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Device build of ESP-Mosaico USB Device and its System Update bundle.
#   tools/build.sh [build dir] [extra idf.py args...]
#   PORT_IRIS_CONTROL=tcp tools/build.sh     # optional Wi-Fi TCP control (unauthenticated LAN access)
# The default is UART0 control at 115200 on every invocation, including a retained TCP build.
# ESP-IDF must be the framework's pinned checkout (7b9cc1ac...). ESP_MOSAICO_VIBE
# defaults to the workspace checkout, which is only read.
set -o pipefail
cd "$(dirname "$0")/.." || exit 1
B=${1:-build}
[ $# -gt 0 ] && shift
CONTROL=${PORT_IRIS_CONTROL:-uart}
case "$CONTROL" in
    tcp|uart) ;;
    *) echo "PORT_IRIS_CONTROL must be tcp or uart (got '$CONTROL')"; exit 10 ;;
esac
CONTROL_DEFAULTS="sdkconfig.iris.$CONTROL.defaults"
PROFILE_ARGS=("-DPORT_IRIS_CONTROL=$CONTROL" "-DESP_IRIS_BUILD_PROFILE=$CONTROL"
              "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.application.defaults")
export IDF_PATH=${PORT_IDF_PATH:-$HOME/.espressif/esp-idf-pinned-7b9}
want=7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe
have=$(git -C "$IDF_PATH" rev-parse HEAD 2>/dev/null)
[ "$have" = "$want" ] || {
    echo "ESP-IDF at $IDF_PATH is ${have:-not a git checkout}, need $want. To get it:"
    echo "  git clone https://github.com/espressif/esp-idf \"$IDF_PATH\""
    echo "  git -C \"$IDF_PATH\" checkout $want"
    echo "  git -C \"$IDF_PATH\" submodule update --init --recursive && \"$IDF_PATH/install.sh\""
    echo "or point PORT_IDF_PATH at such a checkout."
    exit 8
}
# export.sh activates the IDF Python itself; this only prefers the pinned environment when present.
IDF_PY_ENV=$HOME/.espressif/python_env/idf6.2_py3.14_env/bin
if [ -d "$IDF_PY_ENV" ]; then export PATH=$IDF_PY_ENV:$PATH; fi
export ESP_MOSAICO_VIBE=${ESP_MOSAICO_VIBE:-$(cd ../../src/esp-mosaico-vibe && pwd)}
source "$IDF_PATH/export.sh" > /dev/null 2>&1 || { echo "ESP-IDF export failed"; exit 9; }
command -v idf.py > /dev/null || { echo "no idf.py (export.sh failed)"; exit 9; }
mkdir -p "$B" || exit $?
LOG=$B/build.log
# Retained build configurations must follow the application's capture contract.
# Changing only sdkconfig.defaults would otherwise retain obsolete format tables
# as well as their old default choices, producing different images in clean builds.
python3 - "$B/sdkconfig" sdkconfig.defaults sdkconfig.application.defaults "$CONTROL_DEFAULTS" sdkconfig.bootloader.defaults <<'PY' || exit $?
import pathlib
import re
import sys

config, *defaults_paths = map(pathlib.Path, sys.argv[1:])
if config.exists():
    defaults = {}
    for defaults_path in defaults_paths:
        content = defaults_path.read_text()
        defaults.update(re.findall(r'^(CONFIG_[A-Za-z0-9_]+)=(.*)$', content, re.M))
        defaults.update((key, 'n') for key in re.findall(
            r'^# (CONFIG_[A-Za-z0-9_]+) is not set$', content, re.M))
    keys = (
        'CONFIG_APP_PROJECT_VER',
        'CONFIG_ESPTOOLPY_FLASHMODE_QIO',
        'CONFIG_BOOTLOADER_LOG_LEVEL_NONE',
        'CONFIG_ESP_IRIS_TRANSPORT_USB',
        'CONFIG_ESP_IRIS_TRANSPORT_USB_SERIAL_JTAG',
        'CONFIG_ESP_IRIS_TRANSPORT_UART',
        'CONFIG_ESP_IRIS_TRANSPORT_TCP',
        'CONFIG_ESP_IRIS_DATA_LINK',
        'CONFIG_ESP_IRIS_CONSOLE_EXTERNAL_INPUT',
        'CONFIG_ESP_CONSOLE_UART_DEFAULT',
        'CONFIG_ESP_CONSOLE_UART_BAUDRATE',
        'CONFIG_ESP_IRIS_UART_NUM',
        'CONFIG_ESP_IRIS_UART_BAUDRATE',
        'CONFIG_ESP_IRIS_UART_TX_GPIO',
        'CONFIG_ESP_IRIS_UART_RX_GPIO',
        'CONFIG_ESP_IRIS_MAX_RPC_HANDLERS',
        'CONFIG_CAMERA_SC101IOT_DVP_YUV422_480X640_15FPS',
        'CONFIG_CAMERA_SC101IOT_DVP_YUV422_640X480_15FPS',
        'CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_15FPS',
        'CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_25FPS',
        'CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_640X480_15FPS',
        'CONFIG_CAMERA_SC101IOT_POWER_ON_DELAY_US',
        'CONFIG_CAMERA_OV3640_DVP_YUV422_UYVY_640X480_30FPS',
        'CONFIG_CAMERA_OV3640_DVP_JPEG_2048X1536_15FPS',
        'CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_640X480_30FPS',
        'CONFIG_I2C_ISR_IRAM_SAFE',
        'CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION',
        'CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM',
        'CONFIG_NAND_FLASH_ENABLE_BDL',
        'CONFIG_LITTLEFS_OBJ_NAME_LEN',
        'CONFIG_LITTLEFS_CACHE_SIZE',
        'CONFIG_LITTLEFS_LOOKAHEAD_SIZE',
        'CONFIG_LITTLEFS_MALLOC_STRATEGY_SPIRAM',
        'CONFIG_LITTLEFS_USE_MTIME',
    )
    choices = ('CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_', 'CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_',
               'CONFIG_LITTLEFS_MALLOC_STRATEGY_', 'CONFIG_BOOTLOADER_LOG_LEVEL_')
    def setting(key):
        value = defaults.get(key, 'n')
        return f'# {key} is not set' if value == 'n' else f'{key}={value}'

    lines, seen = [], set()
    for line in config.read_text().splitlines():
        match = re.match(r'^(?:# )?(CONFIG_[A-Za-z0-9_]+)(?:=| is not set)', line)
        if match:
            key = match[1]
            if key in keys or key.startswith(choices):
                seen.add(key)
                line = setting(key)
        lines.append(line)
    lines.extend(setting(key) for key in keys if key not in seen)
    updated = '\n'.join(lines) + '\n'
    if config.read_text() != updated:
        config.write_text(updated)
PY
echo "Iris control=$CONTROL (SDK dependency profile=$CONTROL)"
# ENV-only compiler overrides are not CMake cache entries. Reconfigure on every
# invocation so a plain build cannot retain an earlier legacy/trace override.
idf.py -B "$B" "${PROFILE_ARGS[@]}" ${PORT_IRIS_PYTHON:+"-DESP_IRIS_PYTHON=$PORT_IRIS_PYTHON"} "$@" reconfigure build > "$LOG" 2>&1
rc=$?
echo "build($B)=$rc"
grep -E "error:|warning:|FAILED|CMake Error" "$LOG" | head -30
[ $rc = 0 ] || exit $rc
# The System Update bundle needs the ESP-Iris host runtime, which
# `mosaico.py iris system-update --project .` provisions and builds itself.
ARTIFACTS=("$B/usb_device.bin")
if [ -n "${PORT_IRIS_PYTHON:-}" ]; then
    idf.py -B "$B" "${PROFILE_ARGS[@]}" "-DESP_IRIS_PYTHON=$PORT_IRIS_PYTHON" "$@" system-update-bundle >> "$LOG" 2>&1 || { tail -30 "$LOG"; exit 1; }
    echo "bundle($B)=0"
    ARTIFACTS+=("$B"/*.irisfw)
else
    # Never leave a stale .irisfw from a previous control profile (e.g. TCP)
    # alongside a freshly built UART usb_device.bin.
    rm -f "$B"/*.irisfw
fi
shasum -a 256 "$B/usb_device.elf" | awk '{print "ELF sha256", $1}'
for artifact in "${ARTIFACTS[@]}"; do
    [ -e "$artifact" ] || continue
    bytes=$(stat -f '%z' "$artifact" 2>/dev/null || stat -c '%s' "$artifact" 2>/dev/null)
    [ -n "$bytes" ] && printf '%s %s\n' "$bytes" "$artifact"
done
exit 0
