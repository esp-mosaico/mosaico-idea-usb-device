#!/usr/bin/env python3
"""Run actual TinyUSB parser/sizing/feedback for AUDIO A/B and unchanged DISPLAY."""
import importlib.util
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build-test/audio-service'

def main():
    OUT.mkdir(parents=True,exist_ok=True)
    spec=importlib.util.spec_from_file_location('audio_patch',ROOT/'components/usbx/tools/patch_audio_uac1.py')
    patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
    source=patch.patched((ROOT/'managed_components/espressif__tinyusb/src/class/audio/audio_device.c').read_bytes())
    runtime=(ROOT/'components/usbx/usbx_audio.c').read_text()
    match=re.search(r'^void tud_audio_feedback_params_cb\([^;]*?\)\s*\{',runtime,re.M)
    if not match:raise ValueError('Missing production feedback parameters callback')
    at=match.end();depth=1
    while depth:
        depth+=(runtime[at]=='{')-(runtime[at]=='}');at+=1
    callback='#include "usbx_priv.h"\n'+runtime[match.start():at]+'\n'
    cc=shlex.split(os.environ.get('CC') or ('/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists() else shutil.which('clang') or 'cc'))
    flags=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fno-omit-frame-pointer',
           '-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-DTUP_DCD_ENDPOINT_MAX=8',
           '-DCFG_TUSB_MCU=OPT_MCU_NONE','-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"']
    if sys.platform=='darwin':
        flags+=['-isysroot',subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()];strip='-Wl,-dead_strip'
    else:strip='-Wl,--gc-sections'
    includes=['components/usbx/tests/stubs','components/usbx/include','components/usbx','components/usbx/tusb',
              'managed_components/espressif__tinyusb/src','managed_components/espressif__tinyusb/src/class/audio']
    data_base='((tud_speed_get() == TUSB_SPEED_FULL) ? 1000 : 8000)'
    if source.count(data_base)!=2:raise ValueError('Packet timing negative-control anchor changed')
    feedback_base='uint32_t const frame_div = (TUSB_SPEED_FULL == tud_speed_get()) ? 1000 : 8000;'
    if source.count(feedback_base)!=1:raise ValueError('Feedback timing negative-control anchor changed')
    variants=[('default',None,source,False),('legacy-interval-1',1,source,False),
              ('wrong-packet-time-base',4,source.replace(data_base,'1000'),True),
              ('wrong-feedback-time-base',4,source.replace(feedback_base,
                  'uint32_t const frame_div = 1000;'),True)]
    results=[]
    for label,interval,variant,negative in variants:
        directory=OUT/label;directory.mkdir(exist_ok=True)
        (directory/'audio_device_patched.c').write_text(variant)
        (directory/'feedback_params.c').write_text(callback)
        binary=directory/'audio-service-host'
        override=[] if interval is None else [f'-DUAC1_HS_STREAM_INTERVAL={interval}']
        command=[*cc,*flags,*override,f'-DTEST_EXPECT_UAC1_INTERVAL={interval or 4}',*('-I'+str(ROOT/p) for p in includes),
                 '-I'+str(directory),str(ROOT/'components/usbx/tests/audio_service_host.c'),
                 str(ROOT/'components/usbx/usbx_desc.c'),str(ROOT/'managed_components/espressif__tinyusb/src/common/tusb_fifo.c'),
                 str(directory/'feedback_params.c'),strip,'-o',str(binary)]
        result=subprocess.run(command,capture_output=True,text=True)
        (directory/'compile.log').write_text(result.stdout+result.stderr)
        if result.returncode:raise RuntimeError(result.stderr[-5000:])
        run=subprocess.run([str(binary)],capture_output=True,text=True)
        (directory/'run.log').write_text(run.stdout+run.stderr)
        output=run.stdout+run.stderr
        if negative:
            if not run.returncode or 'FAIL AUDIO service parameters' not in output:
                raise AssertionError('Negative control did not expose its HS timing error: '+output)
            print('PASS negative control: '+label)
        elif run.returncode:raise AssertionError(output)
        else:print(run.stdout.strip())
        results.append({'variant':label,'negative_control':negative,'status':'PASS','returncode':run.returncode,
                        'log':str(directory/'run.log')})
    (OUT/'result.json').write_text(json.dumps({'status':'PASS','hardware_io':False,'default_interval':4,
        'tinyusb_patched_sha256':hashlib.sha256(source.encode()).hexdigest(),'variants':results},indent=2)+'\n')

if __name__=='__main__':main()
