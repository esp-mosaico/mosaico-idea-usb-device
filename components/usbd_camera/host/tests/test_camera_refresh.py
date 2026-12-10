#!/usr/bin/env python3
"""Exercise the production descriptor refresh guard with a delayed USB switch."""
import pathlib
import subprocess
from host_compiler import host_cc
ROOT = pathlib.Path(__file__).resolve().parents[4]
OUT = ROOT / "build-test/camera-refresh"
OUT.mkdir(parents=True, exist_ok=True)
s = (ROOT / "components/usbd_cam/usbd_cam.c").read_text()
a = s.index("static void refresh_if_changed(void)")
body = s[a:s.index("\n}", a) + 2]
stub = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
typedef struct {int sensor; unsigned width,height;} usbx_camera_caps_t;
static struct {atomic_bool preparing,selected,module;atomic_uint module_epoch;int caps_mux;usbx_camera_caps_t advertised_caps;} c;
static struct {int64_t refresh_us;unsigned prepared_module_epoch;usbx_camera_caps_t caps;} live;
static int64_t clock_us=10000000;
static unsigned calls;
static int64_t esp_timer_get_time(void){return clock_us;}
static usbx_camera_caps_t usb_caps(const usbx_camera_caps_t *p){return *p;}
static int usbx_camera_refresh(void){calls++;return -1;}
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define ESP_OK 0
"""
test = r"""
int main(void){
 atomic_store(&c.module,true);atomic_store(&c.module_epoch,1);
 live.caps=(usbx_camera_caps_t){1,640,480};
 refresh_if_changed();assert(calls==0 && "inactive Camera must not issue USB refresh");
 atomic_store(&c.selected,true);refresh_if_changed();assert(calls==1);
 for(unsigned i=0;i<100;i++){clock_us+=20000;refresh_if_changed();}
 assert(calls==1 && "failed refresh must back off during re-enumeration");
 clock_us+=1000000;refresh_if_changed();assert(calls==2);
 clock_us+=4000000;atomic_store(&c.preparing,true);refresh_if_changed();assert(calls==2);
 atomic_store(&c.preparing,false);c.advertised_caps=live.caps;live.prepared_module_epoch=1;
 refresh_if_changed();assert(calls==2);
 atomic_store(&c.module_epoch,2);refresh_if_changed();assert(calls==3);
 atomic_store(&c.selected,false);clock_us+=4000000;refresh_if_changed();assert(calls==3);
 puts("PASS descriptor refresh: inactive mode, failed switch, retry, prepare and module change");
}
"""
def run(code, name):
 p=OUT/(name+".c");p.write_text(stub+code+test);out=OUT/name
 subprocess.run([*host_cc(),"-std=c11","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(p),"-o",str(out)],check=True)
 return subprocess.run([str(out)],capture_output=True,text=True)
r=run(body,"refresh");assert r.returncode==0,r.stderr;print(r.stdout,end="")
for name,wrong in (("inactive",body.replace("!atomic_load(&c.selected) || ","")),("retry",body.replace("live.refresh_us = esp_timer_get_time() + 3000000;","if (0) live.refresh_us = esp_timer_get_time() + 3000000;"))):
 assert wrong!=body
 r=run(wrong,name);assert r.returncode!=0,"negative control accepted: "+name
 print("PASS negative control: "+name)
