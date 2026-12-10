#!/usr/bin/env python3
"""Compile real patched DCD control functions against emulated MMIO, no USB IO."""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import re
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build-test/dwc2-iso-native'


def function(source, name):
    match = re.search(r'^(?:static )?(?:void|bool|uint16_t) ' + name + r'\([^;]*?\)\s*\{', source, re.M)
    if not match:
        raise AssertionError('missing actual DCD function ' + name)
    at = match.end()
    depth = 1
    while depth:
        depth += (source[at] == '{') - (source[at] == '}')
        at += 1
    return source[match.start():at]


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    tool = ROOT / 'components/usbx/tools/patch_dwc2_iso.py'
    spec = importlib.util.spec_from_file_location('patch_dwc2_iso', tool)
    patcher = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patcher)
    original = (ROOT / 'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dcd_dwc2.c').read_bytes()
    source = patcher.patch(original)
    try:
        patcher.patch(original + b'\n')
    except RuntimeError:
        pass
    else:
        raise AssertionError('SHA guard accepted modified upstream source')
    isr = function(source, 'dcd_int_handler')
    assert isr.index('handle_rxflvl_irq(rhport)') < isr.index('port_iso_poll(rhport)')
    assert isr.index('handle_ep_irq(rhport, TUSB_DIR_IN)') < isr.index('port_iso_poll(rhport)')
    reset = function(source, 'handle_bus_reset')
    assert '_dcd_data.port_iso_work = 0' in reset and '_dcd_data.port_iso_nak = 0' in reset
    assert reset.index('DCTL_CGONAK') < reset.index('tu_memclr(xfer_status')
    typedefs = source[source.index('typedef struct {'):source.index('static dcd_data_t _dcd_data;') + len('static dcd_data_t _dcd_data;')]
    names = ['edpt_schedule_packets', 'edpt_activate', 'dcd_edpt_xfer', 'dcd_edpt_xfer_fifo',
             'dcd_sof_enable', 'dcd_edpt_close_all', 'handle_rxflvl_irq', 'handle_epin_slave', 'handle_ep_irq',
             'handle_incomplete_iso_in', 'handle_bus_reset']
    actual = typedefs + '\n' + function(source, names[0]) + '\n#include "usbx_dwc2_iso.inc"\n'
    actual += '\n\n'.join(function(source, name) for name in names[1:]) + '\n'
    helper = (ROOT / 'components/usbx/tusb/usbx_dwc2_iso.inc').read_text()
    cc = shlex.split(os.environ.get('CC') or ('/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists() else shutil.which('clang') or 'cc'))
    flags = ['-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-Wno-unused-function', '-Wno-unused-variable', '-fno-omit-frame-pointer',
             '-fsanitize=address,undefined', '-DTUP_DCD_ENDPOINT_MAX=8', '-DCFG_TUSB_MCU=OPT_MCU_NONE',
             '-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"']
    if sys.platform == 'darwin':
        flags += ['-isysroot', subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()]
    includes = ['components/usbx/tests/stubs', 'components/usbx/tusb', 'managed_components/espressif__tinyusb/src',
                'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2']
    variants = [('positive', actual, helper, [], False)]
    variants += [('blind-current-parity', actual.replace('(xfer->port_iso.target & 1u)', '(dsts.frame_number & 1u)'), helper, [], True),
                 ('legacy-immediate-next-parity', actual.replace('(xfer->port_iso.target & 1u) != 0', '(dsts.frame_number & 1u) == 0'),
                    helper.replace('if (((p->target - now) & PORT_ISO_FRAME_MASK) == 1u)', 'if (true)'), [], True),
                 ('callback-clobber', actual, helper.replace('// No old-request mutations after this reentrant callback.',
                    '// Negative control: clobber the synchronously queued replacement after callback.').replace(
                    'dcd_event_xfer_complete(rhport, epnum | (dir ? TUSB_DIR_IN_MASK : 0), bytes, result, true);',
                    'dcd_event_xfer_complete(rhport, epnum | (dir ? TUSB_DIR_IN_MASK : 0), bytes, result, true);\n        p->state = PORT_ISO_IDLE;'), [], True),
                 ('watchdog-before-completion', actual, helper, ['-DNEG_WATCHDOG_FIRST=1'], True),
                 ('wrong-fn-milliseconds', actual, helper, ['-DNEG_WRONG_FN_UNITS=1'], True),
                 ('late-wait-replay', actual, helper.replace('          report = true;\n        }\n      } else if (p->state == PORT_ISO_ARMED)',
                    '          port_iso_choose_target(xfer, now);\n        }\n      } else if (p->state == PORT_ISO_ARMED)'), [], True),
                 ('early-abort-release', actual, helper.replace('(p->disabled_seen || (dep->intr & DIEPINT_EPDISD) != 0)', 'true'), [], True),
                 ('old-txfe-after-callback', actual.replace('(!xfer->port_iso.eligible || xfer->port_iso.state == PORT_ISO_ARMED)', 'true'), helper, [], True),
                 ('reset-leaves-pending', actual.replace('_dcd_data.port_iso_work = 0;', '/* negative: work not cleared */'), helper, [], True),
                 ('skip-in-nak-effective', actual, helper.replace('p->nak_seen || (dep->intr & DIEPINT_INEPNE) != 0', 'true'), [], True),
                 ('flush-with-busy-ahb', actual, helper.replace('(reset & GRSTCTL_AHBIDL) != 0 && (reset & 0x3fu) == 0', 'true'), [], True),
                 ('stuck-phase-after-host-restart', actual, helper.replace('if (++p->misses >= 3)', 'if (false)'), [], True),
                 ('replay-unwritten-fifo', actual, helper.replace('const uint16_t remaining = p->fifo_reserved - p->fifo_consumed;', 'const uint16_t remaining = 0;'), [], True),
                 ('lose-epdisd-on-w1c', actual.replace('XFER_CTL_BASE(epnum, dir)->port_iso.disabled_seen = true;', 'XFER_CTL_BASE(epnum, dir)->port_iso.disabled_seen = false;'), helper, [], True)]
    results = []
    for label, body, fragment, extra, negative in variants:
        directory = OUT / label
        directory.mkdir(exist_ok=True)
        (directory / 'generated_dwc2_functions.h').write_text(body)
        (directory / 'usbx_dwc2_iso.inc').write_text(fragment)
        command = [*cc, *flags, *extra, '-I' + str(directory), *('-I' + str(ROOT / p) for p in includes),
                   str(ROOT / 'components/usbx/tests/dwc2_iso_host.c'),
                   str(ROOT / 'managed_components/espressif__tinyusb/src/common/tusb_fifo.c'), '-o', str(directory / 'dwc2-iso-host')]
        compile = subprocess.run(command, capture_output=True, text=True)
        (directory / 'compile.log').write_text(compile.stdout + compile.stderr)
        if compile.returncode:
            raise RuntimeError(compile.stderr[-6000:])
        run = subprocess.run([str(directory / 'dwc2-iso-host')], capture_output=True, text=True)
        output = run.stdout + run.stderr
        (directory / 'run.log').write_text(output)
        if negative:
            if run.returncode == 0 or 'FAIL line' not in output:
                raise AssertionError(f'ineffective negative control {label}: {output}')
            print('PASS negative control: ' + label)
        elif run.returncode:
            raise AssertionError(output)
        else:
            print(output.strip())
        results.append({'variant': label, 'negative_control': negative, 'status': 'PASS', 'exit_code': run.returncode})
    result = {'status': 'PASS', 'hardware_io': False, 'actual_dcd_functions': names,
              'source_sha256': hashlib.sha256(source.encode()).hexdigest(), 'variants': results,
              'helper_sha256': hashlib.sha256(helper.encode()).hexdigest(),
              'header_sha256': hashlib.sha256((ROOT / 'components/usbx/tusb/usbx_dwc2_iso.h').read_bytes()).hexdigest(),
              'patcher_sha256': hashlib.sha256(tool.read_bytes()).hexdigest(),
              'limits': 'Emulated MMIO models frame expiry, W1C acknowledgements and delayed ISR delivery; actual S31 FN/NAK/disable/flush behavior still requires hardware.'}
    (OUT / 'result.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
