#!/usr/bin/env python3
"""Actual reset hook/queue/class/FIFO and mic worker interleavings. No board IO."""
from pathlib import Path
import argparse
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
CC = shlex.split(os.environ.get('CC') or (
    '/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists()
    else shutil.which('clang') or 'cc'))

def function(text, signature):
    begin = text.index(signature); at = text.index('{', begin); end = at + 1; depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}'); end += 1
    return text[begin:end] + '\n'

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=ROOT/'build-test/bus-reset')
    args = parser.parse_args(); out = args.out.resolve(); out.mkdir(parents=True, exist_ok=True)
    paths = {key: ROOT/path for key, path in {
        'core': 'components/usbx/usbx_core.c', 'audio': 'components/usbx/usbx_audio.c',
        'usbd': 'managed_components/espressif__tinyusb/src/device/usbd.c',
        'class': 'managed_components/espressif__tinyusb/src/class/audio/audio_device.c',
        'fifo': 'managed_components/espressif__tinyusb/src/common/tusb_fifo.c',
        'test': 'components/usbx/tests/bus_reset_host.c',
        'dcd': 'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dcd_dwc2.c',
        'dcd_common_h': 'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dwc2_common.h',
        'dcd_esp32_h': 'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dwc2_esp32.h',
        'dcd_common_c': 'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dwc2_common.c'}.items()}
    text = {k: p.read_text() for k,p in paths.items()}
    hook = function(text['core'], 'void tud_event_hook_cb(')
    assert hook.count('usbx_audio_bus_reset();') == 1
    assert not re.search(r'\b(?:tud_|tusb_|dcd_|ESP_LOG|esp_|osal_queue_)\w*\(', hook.split('{',1)[1])
    reset = function(text['audio'], 'void usbx_audio_bus_reset(')
    assert reset.count('portENTER_CRITICAL_SAFE(&s_mux);') == 1
    assert reset.count('portEXIT_CRITICAL_SAFE(&s_mux);') == 1
    assert not re.search(r'\b(?:tud_|tusb_|dcd_|ESP_LOG|esp_|osal_queue_)\w*\(', reset.split('{',1)[1])
    actual = reset + function(text['audio'], 'static void mic_task(')
    if 'void usbx_audio_suspend(' in text['audio']:
        actual += function(text['audio'], 'void usbx_audio_suspend(')
    lifecycle = function(text['core'], 'void tud_suspend_cb(') + function(text['core'], 'void tud_resume_cb(')
    alt = function(text['audio'], 'bool tud_audio_set_itf_cb(').replace('bool tud_audio_set_itf_cb(', 'bool app_tud_audio_set_itf_cb(', 1)
    actual += alt
    queue = function(text['usbd'], 'TU_ATTR_ALWAYS_INLINE static inline bool queue_event(')
    assert queue.index('osal_queue_send') < queue.index('tud_event_hook_cb')
    queue = queue.replace('osal_queue_send(', 'native_queue_send(')
    config_reset = function(text['usbd'], 'static void configuration_reset(') + function(text['usbd'], 'static void usbd_reset(')
    start = text['usbd'].index('      case DCD_EVENT_BUS_RESET:', text['usbd'].index('void tud_task_ext('))
    stop = text['usbd'].index('      case DCD_EVENT_UNPLUGGED:', start)
    bus_case = text['usbd'][start:stop]
    assert 'usbd_reset(event.rhport);' in bus_case and 'tud_umount_cb' not in bus_case
    spec = importlib.util.spec_from_file_location('dcd_patch', ROOT/'components/usbx/tools/patch_dwc2_lifecycle.py')
    dcd_patch = importlib.util.module_from_spec(spec); spec.loader.exec_module(dcd_patch)
    generated = dcd_patch.generate(*(paths[key].read_bytes() for key in
        ['dcd', 'dcd_common_h', 'dcd_esp32_h', 'dcd_common_c']))
    enum = function(generated['dcd_dwc2.c'], 'static void handle_enum_done(')
    assert 'dcd_event_bus_reset(rhport, speed, true);' in enum
    assert '#define TASK_CORE 0' in text['core']
    # Test-copy pause/overlap observers do not change any real FIFO statements.
    fifo = text['fifo']
    fifo = fifo.replace('#include "tusb_fifo.h"', '#include "tusb_fifo.h"\nvoid native_fifo_before_publish(tu_fifo_t *);\nvoid native_fifo_before_clear(tu_fifo_t *);', 1)
    assert fifo.count('void tu_fifo_clear(tu_fifo_t *f) {') == 1
    fifo = fifo.replace('void tu_fifo_clear(tu_fifo_t *f) {', 'void tu_fifo_clear(tu_fifo_t *f) {\n  native_fifo_before_clear(f);', 1)
    anchor = '    f->wr_idx = advance_index(f->depth, wr_idx, n);'
    assert fifo.count(anchor) == 1
    fifo = fifo.replace(anchor, '    native_fifo_before_publish(f);\n' + anchor, 1)
    spec = importlib.util.spec_from_file_location('patch', ROOT/'components/usbx/tools/patch_audio_uac1.py')
    patch = importlib.util.module_from_spec(spec); spec.loader.exec_module(patch)
    class_source = patch.patched(paths['class'].read_bytes())
    includes = ['components/usbx/tests/stubs', 'components/usbx/include', 'components/usbx', 'components/usbx/tusb',
                'managed_components/espressif__tinyusb/src', 'managed_components/espressif__tinyusb/src/class/audio',
                'managed_components/espressif__tinyusb/src/common']
    flags = ['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function',
             '-pthread','-fno-omit-frame-pointer','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections',
             '-DTUP_DCD_ENDPOINT_MAX=16','-DCFG_TUSB_MCU=OPT_MCU_NONE','-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"']
    strip = '-Wl,--gc-sections'
    if sys.platform == 'darwin':
        flags += ['-isysroot', subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()]
        strip = '-Wl,-dead_strip'
    no_epoch = actual.replace('a.enabled && a.mic_active && epoch == a.mic_epoch', 'a.enabled && a.mic_active')
    assert no_epoch != actual
    variants = [('positive', hook, actual, None),
                ('no-hook', 'void tud_event_hook_cb(uint8_t p,uint32_t e,bool i){(void)p;(void)e;(void)i;}\n', actual, 'FAIL_CLASS_CLEAR_WHILE_MIC_WRITER'),
                ('no-codec-epoch', hook, no_epoch, 'FAIL_OLD_CODEC_CHUNK_ENTERED_NEW_SESSION'),
                ('no-port-guard', hook.replace('rhport == BOARD_TUD_RHPORT && ', ''), actual, 'FAIL line'),
                ('no-event-guard', hook.replace(' && eventid == DCD_EVENT_BUS_RESET', ''), actual, 'FAIL line')]
    results = []
    for name, h, app, expected in variants:
        d = out/name; d.mkdir(exist_ok=True)
        # The no-epoch mutation intentionally makes the captured variable unused.
        if name == 'no-codec-epoch': app = app.replace('uint32_t epoch = a.mic_epoch;', 'uint32_t epoch = a.mic_epoch; (void)epoch;')
        (d/'app_functions.inc').write_text(h + app + lifecycle)
        (d/'queue_event.inc').write_text(queue); (d/'usbd_reset.inc').write_text(config_reset)
        (d/'bus_reset_case.inc').write_text(bus_case)
        (d/'audio_device_patched.c').write_text(class_source); (d/'tusb_fifo_observed.c').write_text(fifo)
        command = [*CC, *flags, *['-I'+str(ROOT/p) for p in includes], '-I'+str(d),
                   str(paths['test']), str(d/'tusb_fifo_observed.c'), strip, '-o', str(d/'reset-test')]
        compiled = subprocess.run(command, capture_output=True, text=True)
        (d/'compile.log').write_text(compiled.stdout + compiled.stderr)
        (d/'command.json').write_text(json.dumps(command,indent=2)+'\n')
        if compiled.returncode: raise RuntimeError(name + ': ' + compiled.stderr[-6000:])
        run = subprocess.run([str(d/'reset-test')], capture_output=True, text=True, timeout=15)
        output = run.stdout + run.stderr; (d/'run.log').write_text(output)
        if expected:
            assert run.returncode != 0 and expected in output, (name, run.returncode, output)
        else: assert run.returncode == 0 and 'PASS' in output, (name, run.returncode, output)
        print(name + ': ' + output.strip())
        results.append({'variant':name,'status':'PASS','negative_control':bool(expected),'returncode':run.returncode,'log':str(d/'run.log')})
    (out/'result.json').write_text(json.dumps({'status':'PASS','hardware_IO':False,
        'source_sha256':{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in paths.values()},
        'actual_pinned_after_enqueue_hook':True, 'actual_configuration_and_class_reset':True,
        'actual_fifo_copy_publish_clear':True, 'model_limit':'Same-core genuine IRQ ordering; no arbitrary task-event guarantee or hardware race reproduction.',
        'variants':results},indent=2)+'\n')

if __name__ == '__main__': main()
