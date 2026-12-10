#!/usr/bin/env python3
"""Offline actual ISR/task mailbox+counter interleavings and old negative controls."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
ROOT=Path(__file__).resolve().parents[4]
OUT=ROOT/'build-test/audio-runtime'


def function(source,name):
    found=re.search(r'^(?:static )?(?:void|int|bool) '+name+r'\([^;]*?\)\s*\{',source,re.M)
    if not found:raise ValueError('Missing runtime function '+name)
    depth=1;end=found.end()
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[found.start():end]+'\n'


def run(name,source,expected=()):
    directory=OUT/name;directory.mkdir(parents=True,exist_ok=True)
    state=source[source.index('static struct {'):source.index('static portMUX_TYPE s_mux')]
    if 'audio_log_t log;' in state:
        typedef=re.search(r'typedef struct \{.*?\} audio_log_t;',source,re.S)[0]
        state=typedef+'\n'+state
        access='#define LOG(name) a.log.name\n'
    else:access='#define LOG(name) a.log_##name\n'
    constants=[]
    for key in ['SPK_BYTES_PER_MS','DMA_FRAMES','DMA_BUFS','MIC_CHUNK','NEW_PLAY_GAP_US','PLAYING_HOLD_US',
                'MIC_GAIN_DB','FFT_N','LOG_EVERY_US','TASK_STACK','TASK_PRIO']:
        constants.append(re.search(r'^#define '+key+r'\s+[^\n]+$',source,re.M)[0])
    state='\n'.join(constants)+'\n'+state+'static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;\n'
    (directory/'runtime_state.inc').write_text(state)
    names=['notify']
    for helper in ['speaker_take_chunk','speaker_log_commit','audio_log_snapshot']:
        if helper+'(' in source:names.append(helper)
    names+=['spk_task','mic_task','usbx_audio_suspend','usbx_audio_poll','tud_audio_rx_done_isr','tud_audio_tx_done_isr']
    functions='\n'.join(function(source,key) for key in names)
    # Yield hooks add scheduling points only. Production load/copy/reset, FIFO,
    # counter and codec statements remain compiled verbatim, not reimplemented.
    functions,count=re.subn(r'(\b(?:int )?n = a\.spk_size;)',r'\1 native_after_size_load(n);',functions)
    if count!=1:raise ValueError('Mailbox scheduling anchor changed')
    snapshot='*snapshot = a.log;'
    if snapshot in functions:
        functions=functions.replace(snapshot,snapshot+' native_after_snapshot_copy();',1)
        access='#define HAS_LOG_SNAPSHOT 1\n'+access
    (directory/'runtime_functions.inc').write_text(functions)
    (directory/'runtime_access.inc').write_text(access)
    cc=shlex.split(os.environ.get('CC') or ('/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists() else shutil.which('clang') or 'cc'))
    flags=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function',
           '-pthread','-fno-omit-frame-pointer','-fsanitize=address,undefined']
    if sys.platform=='darwin':flags+=['-isysroot',subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()]
    binary=directory/'audio-runtime-test'
    compiled=subprocess.run([*cc,*flags,'-I',str(directory),str(ROOT/'components/usbx/tests/runtime/audio_runtime_test.c'),'-o',str(binary)],capture_output=True,text=True)
    (directory/'compile.log').write_text(compiled.stdout+compiled.stderr)
    if compiled.returncode:raise RuntimeError(name+' compile: '+compiled.stderr[-5000:])
    result=subprocess.run([str(binary)],capture_output=True,text=True,timeout=15)
    output=result.stdout+result.stderr;(directory/'run.log').write_text(output)
    if expected:
        if not result.returncode or any(marker not in output for marker in expected):raise AssertionError(name+' negative control failed: '+output)
    elif result.returncode:raise AssertionError(name+': '+output)
    print(name+': '+output.strip())
    return {'variant':name,'status':'PASS','negative_control':bool(expected),'source_sha256':hashlib.sha256(source.encode()).hexdigest(),
            'log':str(directory/'run.log')}


def unlock_function(source,name):
    old=function(source,name)
    new=old.replace('    portENTER_CRITICAL_SAFE(&s_mux);\n','').replace('    portEXIT_CRITICAL_SAFE(&s_mux);\n','')
    return source.replace(old,new,1)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',type=Path,default=ROOT/'components/usbx/usbx_audio.c')
    parser.add_argument('--legacy',action='store_true')
    args=parser.parse_args();source=args.source.read_text();OUT.mkdir(parents=True,exist_ok=True)
    if args.legacy:
        results=[run('legacy-original',source,['FAIL mailbox zero-load publication survives consumer clear:',
                     'FAIL log increments survive slow print and next snapshot exactly once:'])]
    else:
        results=[run('fixed',source)]
        for name,fn,marker in [('unlocked-rx','tud_audio_rx_done_isr','FAIL mailbox zero-load publication survives consumer clear:'),
             ('unlocked-tx','tud_audio_tx_done_isr','FAIL TX writer participates in snapshot lock:'),
             ('unlocked-worker','speaker_log_commit','FAIL speaker writer participates in snapshot lock:'),
             ('unlocked-mic','mic_task','FAIL mic writer participates in snapshot lock:')]:
            results.append(run(name,unlock_function(source,fn),[marker]))
        snapshot=function(source,'audio_log_snapshot')
        reset='    a.log = (audio_log_t){.out_min = UINT16_MAX, .in_min = UINT16_MAX};\n'
        assert snapshot.count(reset)==1
        late=source.replace(snapshot,snapshot.replace(reset,''),1)
        poll=function(late,'usbx_audio_poll')
        late=late.replace(poll,poll[:-2]+'    portENTER_CRITICAL_SAFE(&s_mux);\n'+reset+'    portEXIT_CRITICAL_SAFE(&s_mux);\n}\n',1)
        results.append(run('old-late-counter-reset',late,['FAIL log increments survive slow print and next snapshot exactly once:']))
    (OUT/('legacy-proof.json' if args.legacy else 'checks.json')).write_text(json.dumps(results,indent=2)+'\n')
    print('Logs: '+str(OUT))

if __name__=='__main__':main()
