#!/usr/bin/env python3
"""Verify the fast VGA derivation and capture-side preview budget."""
from host_compiler import host_cc
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build-test/factory-camera/stream-policy'
OUT.mkdir(parents=True, exist_ok=True)
spec = importlib.util.spec_from_file_location('power_patch', ROOT / 'tools/patch_camera_power.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
tables = ROOT / 'managed_components/espressif__esp_cam_sensor/sensors/sc101iot/private_include'
vendor = (tables / 'sc101iot_dvp_8bit_20Minput_1280x720_yuv422_uyvy_25fps.h').read_bytes()
vga = (tables / 'sc101iot_dvp_8bit_20Minput_640x480_yuv422_uyvy_15fps.h').read_text()
derived = patch.fast_vga_table(vendor)


def registers(text):
    page, result = 0, []
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    for address, value in re.findall(r'\{\s*(0x[0-9a-f]+),\s*([^}]+)\}', text):
        address = int(address, 16)
        if address == 0xf0:
            page = int(value, 16)
        else:
            result.append(((page << 8) | address, value.strip()))
    return result


original, actual, crop = registers(vendor.decode()), registers(derived), dict(registers(vga))
window = range(0x0170, 0x0176)
assert len(original) == len(actual)
for (a, old), (b, new) in zip(original, actual):
    assert a == b
    assert new == (crop[a] if a in window else old), (hex(a), old, new)
assert dict(actual)[0x36ed] == '0x18' and dict(actual)[0x01f4] == '0x08'
for corrupt in (vendor + b'\n', vendor.replace(b'{0xf4, 0x08}', b'{0xf4, 0x01}', 1)):
    try:
        patch.fast_vga_table(corrupt)
        raise AssertionError('unreviewed sensor table accepted')
    except ValueError:
        pass

source = OUT / 'budget.c'
source.write_text(r'''
#include <assert.h>
#include <stdio.h>
#include <usbd_camera_preview_budget.h>
#include "usbd_camera_capture_clock.h"
int main(void) {
    assert(usbd_camera_capture_clock_divider() == 1U);
    assert(usbd_camera_capture_clock_set(2U));
    assert(usbd_camera_capture_clock_divider() == 2U);
    assert(!usbd_camera_capture_clock_set(0U) && !usbd_camera_capture_clock_set(3U));
    assert(usbd_camera_capture_clock_divider() == 2U);
    assert(usbd_camera_capture_clock_set(1U) && usbd_camera_capture_clock_divider() == 1U);
    assert(usbd_camera_capture_sensor_phase() == 0U);
    assert(usbd_camera_capture_sensor_rate() == 25U);
    for (unsigned rate = 15; rate <= 25; rate += (rate == 15 ? 10 : 5)) {
        assert(usbd_camera_capture_sensor_rate_set(rate));
        assert(usbd_camera_capture_sensor_rate() == rate);
    }
    assert(!usbd_camera_capture_sensor_rate_set(0) && !usbd_camera_capture_sensor_rate_set(30));
    assert(usbd_camera_capture_sensor_rate() == 25U);
    for (unsigned phase = 0; phase < 4; phase++) {
        assert(usbd_camera_capture_sensor_phase_set(phase));
        assert(usbd_camera_capture_sensor_phase() == phase);
        assert(!usbd_camera_capture_sensor_phase_set(4U));
        assert(usbd_camera_capture_sensor_phase() == phase);
    }
    usbd_camera_preview_budget_t b = {0};
    unsigned admitted = 0;
    for (uint32_t t = 0; t < 60000; t++) {
        if (!usbd_camera_preview_due(&b, t, true)) continue;
        /* Busy/mailbox-full attempts do not consume the next deadline. */
        if (t % 200 < 7) continue;
        admitted++;
        usbd_camera_preview_admitted(&b, t, true);
    }
    assert(admitted == 300);
    assert(usbd_camera_preview_due(&b, 80000, true));
    usbd_camera_preview_admitted(&b, 80000, true);
    assert(!usbd_camera_preview_due(&b, 80001, true));
    assert(usbd_camera_preview_due(&b, 80001, false));
    assert(!b.armed && usbd_camera_preview_due(&b, 80001, true));
    b = (usbd_camera_preview_budget_t){0};
    usbd_camera_preview_admitted(&b, UINT32_MAX - 99U, true);
    assert(!usbd_camera_preview_due(&b, 99, true));
    assert(usbd_camera_preview_due(&b, 100, true));
    for (uint32_t period=100;period<=125;period+=25) {
        b=(usbd_camera_preview_budget_t){0};
        assert(usbd_camera_preview_period(&b,period));
        admitted=0;
        for (uint32_t t=0;t<60000;t++) {
            if (!usbd_camera_preview_due(&b,t,true) || t%period<7) continue;
            admitted++;usbd_camera_preview_admitted(&b,t,true);
        }
        assert(admitted==60000/period);
        assert(!usbd_camera_preview_period(&b,0) && !usbd_camera_preview_period(&b,39));
        assert(!usbd_camera_preview_period(&b,1001) && b.period_ms==period);
        assert(usbd_camera_preview_period(&b,200) && !b.armed);
    }
    puts("PASS preview budgets:5/8/10fps, busy retry, no catch-up, detach, period changes and clock wrap");
}
''')
cc = host_cc()
exe = OUT / 'budget'
subprocess.run([*cc, '-std=c11', '-O1', '-g', '-fsanitize=address,undefined',
                '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'components/usbd_camera'),
                str(source), str(ROOT / 'components/usbd_camera/usbd_camera_capture_clock.c'),
                '-o', str(exe)], check=True)
subprocess.run([str(exe)], check=True)
# Prove the gate detects the old unbounded preview schedule.
header = (ROOT / 'components/usbd_camera/usbd_camera_preview_budget.h').read_text()
control = header.replace('const uint32_t period_ms = budget->period_ms ? budget->period_ms : 200U;', 'const uint32_t period_ms = 1U;')
assert control != header
(OUT / 'usbd_camera_preview_budget.h').write_text(control)
negative = OUT / 'unbounded-control'
subprocess.run([*cc, '-std=c11', '-O1', '-g', '-fsanitize=address,undefined',
                '-I' + str(OUT), '-I' + str(ROOT / 'components/usbd_camera'), str(source),
                str(ROOT / 'components/usbd_camera/usbd_camera_capture_clock.c'), '-o', str(negative)], check=True)
run = subprocess.run([str(negative)], capture_output=True, text=True)
assert run.returncode and 'admitted == 300' in run.stderr, run.stderr
print('PASS pinned VGA25 crop and preserved vendor timing;3 negative controls detected')
print('generated table SHA256:', hashlib.sha256(derived.encode()).hexdigest())
