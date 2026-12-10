#!/usr/bin/env python3
"""Drive the actual firmware mode bridge through pause, failure and mode exit."""
from host_compiler import host_cc
import os,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4];OUT=ROOT/'build-test/factory-camera/camera-selection';OUT.mkdir(parents=True,exist_ok=True)
s=(ROOT/'main/usbd_gsp.c').read_text();a=s.index('static void pf_switch(');body=s[a:s.index('\n}',a)+2]
stub=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#define ESP_OK 0
typedef enum {PM_NONE=-1,PM_DISPLAY,PM_AUDIO,PM_CAMERA,PM_INPUT,PM_NETWORK,PM_COUNT} usbd_mode_t;
typedef int usbx_mode_t;
static bool selected,share;
static int result,selection_calls,switch_calls,saves,last_mode,last_saved;
static bool usbx_supported(int m){return m>=0&&m<PM_COUNT;}
static void usbd_net_share(bool on){share=on;}
static int usbx_switch(int m){last_mode=m;switch_calls++;return result;}
static void usbd_cam_selected(bool on){selected=on;selection_calls++;}
static void usbd_board_save_mode(int m){last_saved=m;saves++;}
'''
test=r'''
int main(void){
 selected=true;pf_switch(NULL,PM_NONE);
 assert(selected&&selection_calls==0&&last_mode==PM_NONE&&"USB pause must retain Camera selection");
 result=-1;pf_switch(NULL,PM_AUDIO);assert(selected&&selection_calls==0&&saves==0);
 result=0;pf_switch(NULL,PM_AUDIO);assert(!selected&&selection_calls==1&&saves==1&&last_saved==PM_AUDIO);
 pf_switch(NULL,PM_CAMERA);assert(selected&&selection_calls==2&&saves==2&&last_saved==PM_CAMERA);
 pf_switch(NULL,PM_NONE);assert(selected&&selection_calls==2&&saves==2);
 pf_switch(NULL,PM_NETWORK);assert(!selected&&share&&selection_calls==3&&saves==2);
 int previous=switch_calls;pf_switch(NULL,(usbd_mode_t)999);assert(previous==switch_calls&&selection_calls==3);
 puts("PASS actual mode bridge: Camera pause retention, real mode exit, switch failure, network and invalid mode");
}
'''
cc=host_cc()
def run(code,name):
 p=OUT/(name+'.c');p.write_text(stub+code+test);binary=OUT/name
 subprocess.run([*cc,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=address,undefined',str(p),'-o',str(binary)],check=True)
 return subprocess.run([str(binary)],capture_output=True,text=True)
r=run(body,'selection');assert not r.returncode,r.stderr;print(r.stdout,end='')
wrong=body.replace('if (usbx_switch((usbx_mode_t)mode) == ESP_OK && mode != PM_NONE)', 'if (usbx_switch((usbx_mode_t)mode) == ESP_OK)')
assert wrong!=body;r=run(wrong,'pause-release-control');assert r.returncode and 'USB pause must retain Camera selection' in r.stderr,r.stderr
print('PASS negative control: treating USB pause as Camera exit detected')

camera=(ROOT/'components/usbd_cam/usbd_cam.c').read_text()
a=camera.index('static bool camera_reserves_needed(void)')
reserve=camera[a:camera.index('\n}',a)+2]
reserve_stub=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
static struct {atomic_bool module,selected;} c;
'''
reserve_test=r'''
int main(void){
 atomic_store(&c.module,true);atomic_store(&c.selected,true);
 assert(camera_reserves_needed());
 atomic_store(&c.selected,false);
 assert(camera_reserves_needed()&&"idle banks must survive real USB mode exit");
 atomic_store(&c.module,false);assert(!camera_reserves_needed());
 atomic_store(&c.selected,true);assert(!camera_reserves_needed());
 atomic_store(&c.module,true);assert(camera_reserves_needed());
 puts("PASS actual reserve lifetime: selected Camera, USB pause, other modes, module removal and replacement");
}
'''
stub,test=reserve_stub,reserve_test
r=run(reserve,'reserve-lifetime');assert not r.returncode,r.stderr;print(r.stdout,end='')
wrong=reserve.replace('return atomic_load(&c.module);', 'return atomic_load(&c.module) && atomic_load(&c.selected);')
assert wrong!=reserve;r=run(wrong,'mode-release-control')
assert r.returncode and 'idle banks must survive real USB mode exit' in r.stderr,r.stderr
print('PASS negative control: releasing Camera reserves on USB mode exit detected')
