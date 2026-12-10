#!/usr/bin/env python3
"""Native checks of actual generated IRQ allocation function; no board IO."""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build-test/irq-native'
IDF=Path(os.environ.get('PORT_IDF_PATH',os.environ.get('IDF_PATH',Path.home()/'.espressif/esp-idf-pinned-7b9')))

def function(text,name):
    m=re.search(r'^(?:TU_ATTR_ALWAYS_INLINE )?static inline (?:void|int) '+name+r'\([^;]*?\)\s*\{',text,re.M)
    assert m,name
    end=m.end();depth=1
    while depth:depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[m.start():end]

def main():
    OUT.mkdir(parents=True,exist_ok=True)
    tool=ROOT/'components/usbx/tools/patch_dwc2_irq.py';spec=importlib.util.spec_from_file_location('irq',tool);patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
    raw=ROOT/'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2'
    inputs=[(raw/n).read_bytes() for n in ['dcd_dwc2.c','dwc2_common.h','dwc2_esp32.h']]
    generated=patch.generate(*inputs)
    for index in range(3):
        broken=inputs.copy();broken[index]+=b'\n'
        try:patch.generate(*broken)
        except RuntimeError:pass
        else:raise AssertionError('SHA guard accepted changed input '+str(index))
    text=generated['port_dwc2_esp32.h']
    start=text.index('#ifndef PORT_DWC2_IRQ_LEVEL3')
    end=text.index('#endif',text.index('#if PORT_DWC2_IRQ_LEVEL3 !='))+len('#endif')
    defaults=text[start:end]+'\n'
    body=defaults+function(text,'dwc2_int_set')
    assert generated['dcd_dwc2.c'].count('#include "port_dwc2_common.h"')==1
    assert generated['port_dwc2_common.h'].count('#include "port_dwc2_esp32.h"')==1
    allocator=(IDF/'components/esp_hw_support/include/esp_intr_alloc.h').read_text()
    flags=allocator[allocator.index('//Keep the LEVELx'):allocator.index('/** @addtogroup Intr_Alloc_Pseudo_Src')]+function(allocator,'esp_intr_flags_to_level')+'\n'
    cc='/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists() else shutil.which('clang')
    options=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined','-fno-omit-frame-pointer']
    if sys.platform=='darwin':options+=['-isysroot',subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()]
    variants=[('default',1,None,3,body,False),('legacy-irq1',1,0,1,body,False),('other-controller',0,None,1,body,False),
        ('wrong-default-level',1,None,3,body.replace('#define PORT_DWC2_IRQ_LEVEL3 1','#define PORT_DWC2_IRQ_LEVEL3 0'),True),
        ('lost-irq3',1,None,3,body.replace('PORT_DWC2_IRQ_LEVEL3 ? ESP_INTR_FLAG_LEVEL3','PORT_DWC2_IRQ_LEVEL3 ? ESP_INTR_FLAG_LOWMED'),True),
        ('foreign-cpu-getter',1,None,3,body.replace('cpu == esp_cpu_get_core_id() && ','true && '),True),
        ('free-with-stale-handle',1,None,3,body.replace('usb_ih[rhport] = NULL;','/* stale handle */'),True),
        ('repeated-enable-leaks',1,None,3,body.replace('if (usb_ih[rhport] != NULL) {','if (false) {',1),True)]
    results=[]
    for name,s31,irq3,expected,code,negative in variants:
        directory=OUT/name;directory.mkdir(exist_ok=True);(directory/'pinned_irq_flags.h').write_text(flags);(directory/'generated_irq_function.h').write_text(code)
        override=[] if irq3 is None else [f'-DPORT_DWC2_IRQ_LEVEL3={irq3}']
        binary=directory/'irq-host';cmd=[cc,*options,f'-DTEST_S31={s31}',f'-DTEST_EXPECT_PRIORITY={expected}',*override,'-I'+str(directory),str(ROOT/'components/usbx/tests/dwc2_irq_host.c'),'-o',str(binary)]
        compile=subprocess.run(cmd,capture_output=True,text=True);(directory/'compile.log').write_text(compile.stdout+compile.stderr)
        if compile.returncode:raise RuntimeError(compile.stderr[-5000:])
        run=subprocess.run([str(binary)],capture_output=True,text=True);out=run.stdout+run.stderr;(directory/'run.log').write_text(out)
        if negative:
            if run.returncode==0 or 'FAIL line' not in out:raise AssertionError('ineffective control '+name+': '+out)
            print('PASS negative control: '+name,flush=True)
        elif run.returncode:raise AssertionError(out)
        else:print(out.strip(),flush=True)
        results.append({'name':name,'negative':negative,'status':'PASS','exit_code':run.returncode})
    (OUT/'result.json').write_text(json.dumps({'status':'PASS','hardware_io':False,'variants':results,'generated_headers':{k:hashlib.sha256(v.encode()).hexdigest() for k,v in generated.items()},'allocator_header_sha256':hashlib.sha256(allocator.encode()).hexdigest()},indent=2)+'\n')

if __name__=='__main__':main()
