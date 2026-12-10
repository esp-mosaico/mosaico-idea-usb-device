#!/usr/bin/env python3
"""Feed current production descriptor bytes to the actual DCD scope paths."""
from pathlib import Path
import hashlib, importlib.util, json, os, re, shlex, shutil, subprocess, sys
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build-test/dwc2-iso-scope'
def module(name,path):
 s=importlib.util.spec_from_file_location(name,path);m=importlib.util.module_from_spec(s);s.loader.exec_module(m);return m
def configurations(cc,flags,includes):
 # Compile the real descriptors with the same existing native TinyUSB stubs.
 # This keeps the scope regression independent of disposable firmware ELFs.
 probe=OUT/'descriptors.c'
 probe.write_text(r'''
#include <stdio.h>
#include <string.h>
#include "usbx_priv.h"
int esp_read_mac(uint8_t *out,int kind) {(void)kind;memset(out,0,6);return 0;}
const char *usbx_net_mac_string(void) {return "313233343536";}
tusb_speed_t tud_speed_get(void) {return TUSB_SPEED_HIGH;}
int main(void) {
  const usbx_mode_t modes[]={USBX_AUDIO,USBX_DISPLAY,USBX_CAMERA,USBX_INPUT,USBX_NETWORK};
  const char *names[]={"AUDIO","DISPLAY","CAMERA","INPUT","NETWORK"};
  for(unsigned i=0;i<sizeof(modes)/sizeof(modes[0]);i++) {
    g_usbx_desc_mode=modes[i];const uint8_t *p=tud_descriptor_configuration_cb(0);
    unsigned n=p[2]|((unsigned)p[3]<<8);printf("%s ",names[i]);
    for(unsigned at=0;at<n;at++)printf("%02x",p[at]);
    puts("");
  }
  return 0;
}
''')
 result=[]
 for label,extra in [('current',[]),('legacy-b1',['-DUAC1_HS_STREAM_INTERVAL=1'])]:
  binary=OUT/('descriptors-'+label)
  command=[*cc,*flags,*extra,*includes,str(probe),str(ROOT/'components/usbx/usbx_desc.c'),'-o',str(binary)]
  compiled=subprocess.run(command,capture_output=True,text=True)
  (OUT/('descriptors-'+label+'.compile.log')).write_text(compiled.stdout+compiled.stderr)
  assert compiled.returncode==0,compiled.stderr
  run=subprocess.run([str(binary)],capture_output=True,text=True,check=True)
  lines=run.stdout.splitlines();assert len(lines)==5
  for line in lines:
   group,raw=line.split();data=bytes.fromhex(raw)
   assert len(data)==data[2]+(data[3]<<8)
   if label=='current':result.append((group,data))
   elif group=='AUDIO':result.append(('LEGACY_B1',data))
 return result
def main():
 OUT.mkdir(parents=True,exist_ok=True)
 cc=shlex.split(os.environ.get('CC') or ('/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists() else shutil.which('clang') or 'cc'))
 flags=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-variable','-Wno-unused-function','-fsanitize=address,undefined','-fno-sanitize-recover=undefined','-fno-omit-frame-pointer','-DTUP_DCD_ENDPOINT_MAX=16','-DCFG_TUSB_MCU=OPT_MCU_NONE','-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"']
 if sys.platform=='darwin':flags+=['-isysroot',subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()]
 incs=['components/usbx/tests/stubs','components/usbx/include','components/usbx','components/usbx/tusb','managed_components/espressif__tinyusb/src','managed_components/espressif__tinyusb/src/portable/synopsys/dwc2']
 includes=['-I'+str(ROOT/p) for p in incs]
 fixtures=[];configs=[]
 for group,data in configurations(cc,flags,includes):
  configs.append({'group':group,'config_sha256':hashlib.sha256(data).hexdigest()});at=0
  while at<len(data):
   n=data[at];assert n>=2 and at+n<=len(data)
   if data[at+1]==5:
    raw=data[at:at+n];assert 7<=n<=9
    fixtures.append({'group':group,'raw':list(raw),'expected_hs':group=='AUDIO' and raw[2] in [1,0x81]})
   at+=n
 fixture='typedef struct {const char* group; unsigned char raw[9]; bool expected_hs;} actual_ep_case_t;\nstatic const actual_ep_case_t actual_eps[]={\n'
 fixture+='\n'.join('{"'+x['group']+'",{'+','.join(map(str,x['raw']))+'},'+str(x['expected_hs']).lower()+'},' for x in fixtures)+'\n};\n#define ACTUAL_EP_COUNT (sizeof(actual_eps)/sizeof(actual_eps[0]))\n'
 ext=module('extract',ROOT/'components/usbx/tests/test_dwc2_iso.py');patch=module('patch',ROOT/'components/usbx/tools/patch_dwc2_iso.py')
 source=patch.patch((ROOT/'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dcd_dwc2.c').read_bytes());helper=(ROOT/'components/usbx/tusb/usbx_dwc2_iso.inc').read_text();types=source[source.index('typedef struct {'):source.index('static dcd_data_t _dcd_data;')+len('static dcd_data_t _dcd_data;')]
 names=['edpt_schedule_packets','edpt_activate','dcd_edpt_xfer','dcd_edpt_xfer_fifo','dcd_sof_enable','dcd_edpt_close_all','handle_rxflvl_irq','handle_epin_slave','handle_ep_irq','handle_incomplete_iso_in','handle_bus_reset'];actual=types+'\n'+ext.function(source,names[0])+'\n#include "usbx_dwc2_iso.inc"\n'+'\n'.join(ext.function(source,n) for n in names[1:])
 harness=(ROOT/'components/usbx/tests/dwc2_iso_host.c').read_text().split('static void scope(void)')[0]
 # Use the actual pinned S31 sixteen-endpoint geometry. DISPLAY feedbackEP4
 # already exceeds the older four-endpoint scheduling-only mock.
 harness=harness.replace('#define DWC2_EP_MAX 4','#define DWC2_EP_MAX 16').replace('.ep_count=4','.ep_count=16').replace('return 4;','return 16;').replace('packets[4][256]','packets[16][256]').replace('n<4','n<16')
 # Reproduce the real TinyUSB feedback callback's4-byte synchronous requeue.
 harness=harness.replace('tu_edpt_dir(ep)?192:196','ep==0x82?4:tu_edpt_dir(ep)?192:196')
 harness+=(ROOT/'components/usbx/tests/dwc2_iso_scope_host.c').read_text()
 guard='desc->bmAttributes.sync != TUSB_ISO_EP_ATT_NO_SYNC &&';assert helper.count(guard)==1
 variants=[('production',helper,False),('guard-rollback',helper.replace(guard,''),True),('async-data-excluded',helper.replace('p->eligible = !dma_device_enabled(dwc2)','p->eligible = false && !dma_device_enabled(dwc2)'),True)]
 results=[]
 for label,fragment,negative in variants:
  d=OUT/label;d.mkdir(exist_ok=True);(d/'usbx_dwc2_iso.inc').write_text(fragment);(d/'generated_dwc2_functions.h').write_text(actual);(d/'actual_endpoint_cases.inc').write_text(fixture);(d/'test.c').write_text(harness)
  command=[*cc,*flags,'-I'+str(d),*includes,str(d/'test.c'),str(ROOT/'managed_components/espressif__tinyusb/src/common/tusb_fifo.c'),'-o',str(d/'scope-test')]
  c=subprocess.run(command,capture_output=True,text=True);(d/'compile.log').write_text(c.stdout+c.stderr);assert c.returncode==0,c.stderr
  p=subprocess.run([str(d/'scope-test')],capture_output=True,text=True);log=p.stdout+p.stderr;(d/'run.log').write_text(log);assert (p.returncode!=0 and 'FAIL line' in log) if negative else p.returncode==0,log
  if label=='guard-rollback':
   assert int(re.search(r'FAILED=(\d+)',log)[1])>0,log
  results.append({'label':label,'negative_control':negative,'status':'PASS','exit_code':p.returncode,'log':log.strip()});print(label,log.strip(),flush=True)
 (OUT/'result.json').write_text(json.dumps({'status':'PASS','hardware_io':False,'descriptor_source_sha256':hashlib.sha256((ROOT/'components/usbx/usbx_desc.c').read_bytes()).hexdigest(),'configs':configs,'endpoint_fixtures':fixtures,'variants':results,'limits':'Actual descriptors/functions with emulated MMIO prove the scope and private requeue path, not physical USB timing.'},indent=2)+'\n')
if __name__=='__main__':main()
