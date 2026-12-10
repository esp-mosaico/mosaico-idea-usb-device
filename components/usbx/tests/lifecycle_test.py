#!/usr/bin/env python3
"""Focused actual-function lifecycle checks. No board, USB, Gateway or firmware IO."""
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
OUT = ROOT / 'build-test/port-0.3.54/native'
CC = shlex.split(os.environ.get('CC') or (
    '/opt/homebrew/opt/llvm/bin/clang' if Path('/opt/homebrew/opt/llvm/bin/clang').exists()
    else shutil.which('clang') or 'cc'))
SDK = ['-isysroot',subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()] if sys.platform == 'darwin' else []
OUT.mkdir(parents=True,exist_ok=True)

def function(text, signature):
    a=text.index(signature); b=text.index('{',a); depth=1; end=b+1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[a:end]

def swap_fn(text, signature, replacement):
    old=function(text,signature)
    assert text.count(old)==1
    return text.replace(old,replacement,1)

base=(ROOT/'components/usbx/tests/core_host.c').read_text().split('int main(void)')[0]
base=base.replace('#include "../usbx_core.c"','#include USBX_CORE_SOURCE')
base=base.replace('#include <string.h>','#include <string.h>\n#include <stdatomic.h>\n#include <unistd.h>')
insert=r'''
static _Atomic bool queue_live, initialized, irq_live;
static int init_count, deinit_count, raw_deinit_count, hardware_error;
static int fail_init, fail_deinit, fail_irq, disables, ran, close_all_calls;
static bool invalid_role, audio_enabled, pending_setup;
static TaskHandle_t current_task=(void*)1;
static unsigned busy_events;
static struct {uint8_t cfg_num,speed;} _usbd_dev;
static bool queued_set_configuration(uint8_t,tusb_control_request_t const *);
static void busy_pump(void);
static void mailbox_unlocked(void){CHECK(!pthread_mutex_trylock(&s.defer_mux));pthread_mutex_unlock(&s.defer_mux);}
static void dummy(void *p){(void)p;mailbox_unlocked();ran++;}
void usbd_defer_func(osal_task_func_t fn,void *arg,bool isr){(void)fn;(void)arg;(void)isr;CHECK(false && "full1 never references TinyUSB queue from an external producer");}
void port_dwc2_lifecycle_begin(void){hardware_error=0;}
int port_dwc2_lifecycle_error(void){return hardware_error;}
bool port_dwc2_irq_attached(uint8_t port){CHECK(port==0);return irq_live;}
bool tud_inited(void){return initialized;}
TaskHandle_t xTaskGetCurrentTaskHandle(void){return current_task;}
void vTaskDelay(unsigned ticks){CHECK(!irq_live);test_time+=(int64_t)ticks*1000;}
void dcd_int_disable(uint8_t port){CHECK(port==0);mailbox_unlocked();irq_live=false;disables++;}
bool tusb_rhport_init(uint8_t port,const tusb_rhport_init_t *cfg){
    mailbox_unlocked();CHECK(port==0 && cfg && cfg->role==TUSB_ROLE_DEVICE && cfg->speed==TUSB_SPEED_HIGH);
    CHECK(!queue_live && "old queue must be deleted before replacement");
    init_count++;initialized=queue_live=irq_live=true;invalid_role=false;
    if(fail_init){fail_init--;invalid_role=true;return false;}
    if(fail_irq){fail_irq--;irq_live=false;}
    return true;
}
bool tusb_deinit(uint8_t port){
    mailbox_unlocked();CHECK(port==0);deinit_count++;
    if(invalid_role)return false;
    CHECK(!audio_enabled && !s.defer_accepting && s.deferred_count==0);
    CHECK(g_usbx_desc_mode==USBX_NONE);
    initialized=queue_live=irq_live=false;pending_setup=false;
    if(fail_deinit){fail_deinit--;hardware_error=3;}
    return true;
}
bool tud_deinit(uint8_t port){
    mailbox_unlocked();CHECK(port==0);raw_deinit_count++;
    CHECK(!audio_enabled && !s.defer_accepting && s.deferred_count==0);
    initialized=queue_live=irq_live=false;invalid_role=false;pending_setup=false;return true;
}
static void timed_out(int sig){(void)sig;write(2,"EXPECTED_STUCK_LEGACY_FLUSH\n",28);_Exit(77);}
'''
base=base.replace('#include <unistd.h>','#include <unistd.h>\n#include <signal.h>')
base=base.replace('int64_t esp_timer_get_time(void)',insert+'\nint64_t esp_timer_get_time(void)',1)
# The negative transition really enters the original pinned unbounded flush.
h=(ROOT/'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dwc2_common.h').read_text()
flush=function(h,'TU_ATTR_ALWAYS_INLINE static inline void dfifo_flush_tx(')
flush=flush.replace('TU_ATTR_ALWAYS_INLINE static inline void dfifo_flush_tx','static void legacy_flush_tx').replace('dwc2_regs_t','native_regs_t')
base=base.replace('static void timed_out(int sig)', 'typedef struct {volatile uint32_t grstctl;} native_regs_t;\n#define GRSTCTL_TXFFLSH 0x20u\n#define GRSTCTL_TXFFLSH_Msk 0x20u\n#define GRSTCTL_TXFNUM_Pos 6\n'+flush+'\nstatic void timed_out(int sig)',1)
# Execute the pinned SET_CONFIGURATION case itself in the negative dispatch.
u=(ROOT/'managed_components/espressif__tinyusb/src/device/usbd.c').read_text()
config_case=function(u,'    case TUSB_REQ_SET_CONFIGURATION:')
control=r'''
void dcd_sof_enable(uint8_t p,bool on){(void)p;(void)on;}
void dcd_edpt_close_all(uint8_t p){(void)p;native_regs_t regs={0};close_all_calls++;signal(SIGALRM,timed_out);alarm(1);legacy_flush_tx(&regs,0x10);alarm(0);}
static void configuration_reset(uint8_t p){(void)p;_usbd_dev.cfg_num=0;}
static bool process_set_config(uint8_t p,uint8_t n){(void)p;(void)n;return true;}
bool tud_control_status(uint8_t p,tusb_control_request_t const *q){(void)p;(void)q;return true;}
static bool queued_set_configuration(uint8_t rhport,tusb_control_request_t const *p_request){
 switch(p_request->bRequest){
'''+config_case+r'''
 default:return false;
 }
}
'''
base+='\n'+control
base=swap_fn(base,'void tud_task_ext(',r'''void tud_task_ext(uint32_t ms,bool isr){
    CHECK(!isr && queue_live);busy_pump();
    if(pending_setup){_usbd_dev.cfg_num=1;tusb_control_request_t request={.bRequest=TUSB_REQ_SET_CONFIGURATION,.wValue=0};(void)queued_set_configuration(0,&request);}
    test_time+=(int64_t)ms*1000;
}''')
base=swap_fn(base,'bool tud_connect(',r'''bool tud_connect(void){
    mailbox_unlocked();CHECK(initialized && queue_live && irq_live && s.stack_ready);
    CHECK(g_usbx_desc_mode!=USBX_NONE);
    if(g_usbx_desc_mode==USBX_AUDIO)CHECK(audio_enabled);
    connected=true;connects++;return true;
}''')
base=swap_fn(base,'void usbx_audio_enable(',r'''void usbx_audio_enable(bool on){audio_enabled=on;}''')
usbd=(ROOT/'managed_components/espressif__tinyusb/src/device/usbd.c').read_text()
a=usbd.index('  for (unsigned epr = 0;; epr++)',usbd.index('void tud_task_ext('));b=usbd.index('    dcd_event_t event;',a)
base+='\n#undef TU_LOG_USBD\n#define TU_LOG_USBD(...) ((void)0)\nstatic void busy_pump(void){\n'+usbd[a:b]+r'''
    (void)epr;++busy_events;
    CHECK(busy_events<100000 && "continuous queue must hit a finite event budget");
  }
}
static void reset_case(usbx_mode_t mode){
    defer_gate(false);s.task=current_task=(void*)1;s.stack_ready=true;s.req=NULL;pending_requests=0;
    s.mode=g_usbx_desc_mode=mode;s.link=USBX_LINKED;s.mounted=true;
    initialized=queue_live=irq_live=connected=true;audio_enabled=mode==USBX_AUDIO;
    init_count=deinit_count=raw_deinit_count=connects=disconnects=hardware_error=disables=ran=close_all_calls=0;
    fail_init=fail_deinit=fail_irq=0;invalid_role=pending_setup=false;test_time=0;busy_events=0;
    defer_gate(true);
}
static void *publisher(void *p){for(int i=0;i<10000;i++)(void)usbx_defer(dummy,p);return NULL;}
int main(void){
    reset_case(USBX_AUDIO);CHECK(!usbx_defer(NULL,NULL));CHECK(usbx_defer(dummy,NULL));CHECK(usbx_defer(dummy,NULL));
    CHECK(s.deferred_count==1);poll_deferred();CHECK(ran==1);
    for(unsigned i=0;i<4;i++)CHECK(usbx_defer(dummy,(void*)(uintptr_t)(i+1)));
    CHECK(!usbx_defer(dummy,(void*)5));defer_gate(false);CHECK(!s.deferred_count && !usbx_defer(dummy,NULL));
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;pending_setup=true;CHECK(usbx_defer(dummy,NULL));
    do_switch(USBX_NETWORK,false);
    CHECK(init_count==1 && deinit_count==1 && connects==1 && !audio_enabled && disables==1);
    CHECK(g_usbx_desc_mode==USBX_NETWORK && s.defer_accepting && !s.deferred_count && !ran);
    CHECK(!pending_setup && !close_all_calls && test_time==300000);
    s.mode=USBX_AUDIO;do_switch(USBX_AUDIO,false);
    CHECK(init_count==2 && deinit_count==2 && audio_enabled && g_usbx_desc_mode==USBX_AUDIO);
    int inits=init_count;do_switch(USBX_AUDIO,false);CHECK(init_count==inits);
    reset_case(USBX_AUDIO);current_task=(void*)2;do_switch(USBX_NETWORK,false);
    CHECK(!init_count && !deinit_count && g_usbx_desc_mode==USBX_AUDIO);current_task=(void*)1;
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;fail_init=1;do_switch(USBX_NETWORK,false);
    CHECK(init_count==2 && raw_deinit_count==1 && g_usbx_desc_mode==USBX_AUDIO && audio_enabled);
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;s.req=(void*)1;pending_requests=1;fail_init=1;do_switch(USBX_NETWORK,false);
    CHECK(g_usbx_desc_mode==USBX_AUDIO && s.mode==USBX_NETWORK && "same-mode queued retry survives rollback");
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;fail_deinit=1;do_switch(USBX_NETWORK,false);
    CHECK(init_count==1 && g_usbx_desc_mode==USBX_AUDIO && s.stack_ready);
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;fail_irq=1;do_switch(USBX_NETWORK,false);
    CHECK(init_count==2 && g_usbx_desc_mode==USBX_AUDIO && s.stack_ready);
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;fail_init=2;do_switch(USBX_NETWORK,false);
    CHECK(init_count==2 && raw_deinit_count==2 && !s.stack_ready && !initialized && !queue_live);
    CHECK(g_usbx_desc_mode==USBX_NONE && s.mode==USBX_NONE && !s.defer_accepting);
    reset_case(USBX_AUDIO);s.mode=USBX_NETWORK;s.req=(void*)1;pending_requests=1;fail_init=2;do_switch(USBX_NETWORK,false);
    CHECK(g_usbx_desc_mode==USBX_NONE && s.mode==USBX_NETWORK && "same-mode queued retry survives offline fallback");
    reset_case(USBX_AUDIO);s.mode=USBX_NONE;do_switch(USBX_NONE,false);
    CHECK(deinit_count==1 && !init_count && !queue_live && !s.stack_ready);
    reset_case(USBX_AUDIO);pthread_t t;CHECK(!pthread_create(&t,NULL,publisher,NULL));
    for(unsigned i=0;i<1000;i++){defer_gate(false);taskENTER_CRITICAL(&s.defer_mux);CHECK(!s.deferred_count);taskEXIT_CRITICAL(&s.defer_mux);defer_gate(true);}
    CHECK(!pthread_join(t,NULL));defer_gate(false);CHECK(!s.deferred_count);poll_deferred();CHECK(!ran);
    reset_case(USBX_AUDIO);busy_pump();CHECK(busy_events==CFG_TUD_TASK_EVENTS_PER_RUN);
    CHECK(!setup_calls && !live_setup && "mode switches reuse application resources");
    printf("PASS %d actual transition/mailbox-race/rollback checks\n",checks);return 0;
}
'''

clock=r'''
#include "common/tusb_common.h"
#include "portable/synopsys/dwc2/dwc2_type.h"
#include "usbx_lifecycle.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static dwc2_regs_t hw;
static int checks,stall;
static int64_t now_us;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);assert(x);}}while(0)
#undef TU_CHECK_MCU
#define TU_CHECK_MCU(x) ((x)==OPT_MCU_ESP32S31)
#define DWC2_REG(port) (&hw)
static void dwc2_phy_init(dwc2_regs_t *d,uint8_t type){
 (void)type;CHECK(!(d->pcgcctl&(PCGCCTL_STOPPCLK|PCGCCTL_GATEHCLK)) && "ungate before PHY/reset");
}
static void dwc2_phy_update(dwc2_regs_t *d,uint8_t type){(void)d;(void)type;}
static void dwc2_phy_deinit(dwc2_regs_t *d,uint8_t type){(void)d;(void)type;}
static bool check_dwc2(dwc2_regs_t *d){(void)d;return true;}
int64_t esp_timer_get_time(void){
 now_us+=10;
 if(stall!=1 && !(hw.pcgcctl&3))hw.grstctl|=GRSTCTL_AHBIDL;
 if((hw.grstctl&GRSTCTL_CSRST) && stall!=2 && stall!=3 && !(hw.pcgcctl&3)){
  if((hw.gsnpsid&DWC2_CORE_REV_MASK)<(DWC2_CORE_REV_4_20a&DWC2_CORE_REV_MASK))hw.grstctl&=~GRSTCTL_CSRST;
  else hw.grstctl|=GRSTCTL_CSRST_DONE;
 }
 if(stall==4 && (hw.grstctl&GRSTCTL_CSRST_DONE))hw.grstctl&=~GRSTCTL_AHBIDL;
 if(stall!=5)hw.grstctl&=~GRSTCTL_TXFFLSH;
 if(stall!=6)hw.grstctl&=~GRSTCTL_RXFFLSH;
 return now_us;
}
#include "usbx_dwc2_lifecycle.inc"
'''
spec=importlib.util.spec_from_file_location('life',ROOT/'components/usbx/tools/patch_dwc2_lifecycle.py');mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
gen=mod.patch_common((ROOT/'managed_components/espressif__tinyusb/src/portable/synopsys/dwc2/dwc2_common.c').read_bytes())
for signature in ['static bool reset_core(','static bool phy_fs_init(','static bool phy_hs_init(','bool dwc2_core_init(','void dwc2_core_deinit(']:clock+='\n'+function(gen,signature)+'\n'
clock+=r'''
static void setup(uint32_t rev){
 memset(&hw,0,sizeof(hw));hw.gsnpsid=rev;hw.pcgcctl=3;hw.grstctl=GRSTCTL_AHBIDL;
 now_us=0;stall=0;port_dwc2_lifecycle_begin();
}
int main(void){
 setup(DWC2_CORE_REV_4_20a);CHECK(dwc2_core_init(0,true,false));CHECK(!port_dwc2_lifecycle_error());
 CHECK(!(hw.pcgcctl&3));dwc2_core_deinit(0);CHECK((hw.pcgcctl&3)==3);
 CHECK(dwc2_core_init(0,true,false));CHECK(!(hw.pcgcctl&3));
 setup(DWC2_CORE_REV_4_20a-1);CHECK(dwc2_core_init(0,true,false));
 for(int x=1;x<=6;x++){
  setup(x==2?DWC2_CORE_REV_4_20a-1:DWC2_CORE_REV_4_20a);stall=x;
  if(x==1)hw.grstctl=0;
  CHECK(!dwc2_core_init(0,true,false));CHECK(port_dwc2_lifecycle_error()==x);
  CHECK(now_us<=10100 && "bounded lifecycle wait");
 }
 setup(DWC2_CORE_REV_4_20a);stall=3;dwc2_core_deinit(0);
 CHECK(port_dwc2_lifecycle_error()==3 && !(hw.gahbcfg&GAHBCFG_GINT));
 printf("PASS %d actual S31 clock/reset/flush/timeout checks\n",checks);return 0;
}
'''

# Actual pre/post-codec-read production blocks and disable function.
audio=(ROOT/'components/usbx/usbx_audio.c').read_text();body=function(audio,'static void mic_task(')
a=body.index('        portENTER_CRITICAL_SAFE(&s_mux);');b=body.index('        portEXIT_CRITICAL_SAFE(&s_mux);',a)+len('        portEXIT_CRITICAL_SAFE(&s_mux);');pre=body[a:b]
a=body.index('        portENTER_CRITICAL_SAFE(&s_mux);',body.index('esp_codec_dev_read'));b=body.index('        portEXIT_CRITICAL_SAFE(&s_mux);',a)+len('        portEXIT_CRITICAL_SAFE(&s_mux);');post=body[a:b]
mic=r'''
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static int checks,getters,writes;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);assert(x);}}while(0)
#define portENTER_CRITICAL_SAFE(p) pthread_mutex_lock(p)
#define portEXIT_CRITICAL_SAFE(p) pthread_mutex_unlock(p)
static pthread_mutex_t s_mux=PTHREAD_MUTEX_INITIALIZER,codec=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static bool entered,released,rebuilding;
typedef int tu_fifo_t;
static tu_fifo_t fifo;
static struct {bool enabled,suspended,mic_active,spk_active;int spk_size;void *mic;uint32_t mic_epoch;char bands[24];struct{int mic_blocks,mic_lost;}log;} a;
static void open_codecs_once(void){}
static tu_fifo_t *tud_audio_n_get_ep_in_ff(int n){(void)n;CHECK(!rebuilding && "no FIFO getter after disable during init");getters++;return &fifo;}
static unsigned tu_fifo_remaining(tu_fifo_t *f){(void)f;return 4096;}
static void tud_audio_n_write(int n,void *v,unsigned size){(void)n;(void)v;(void)size;writes++;}
'''+function(audio,'void usbx_audio_enable(')+r'''
static void *finish_read(void *unused){
 (void)unused;unsigned char chunk[384];
'''+pre+r'''
 CHECK(active);pthread_mutex_lock(&codec);entered=true;pthread_cond_broadcast(&cv);
 while(!released)pthread_cond_wait(&cv,&codec);pthread_mutex_unlock(&codec);
'''+post+r'''
 return NULL;
}
static void scenario(bool disable,bool reopen,uint32_t epoch){
 memset(&a,0,sizeof(a));a.enabled=a.mic_active=true;a.mic=(void*)1;a.mic_epoch=epoch;
 entered=released=rebuilding=false;getters=writes=0;
 pthread_t t;CHECK(!pthread_create(&t,NULL,finish_read,NULL));
 pthread_mutex_lock(&codec);while(!entered)pthread_cond_wait(&cv,&codec);pthread_mutex_unlock(&codec);
 if(disable)usbx_audio_enable(false);
 if(reopen){usbx_audio_enable(true);a.mic_active=true;}
 rebuilding=disable&&!reopen;
 pthread_mutex_lock(&codec);released=true;pthread_cond_broadcast(&cv);pthread_mutex_unlock(&codec);
 CHECK(!pthread_join(t,NULL));
 if(disable)CHECK(!getters && !writes && !a.log.mic_lost && "old codec chunk must not enter a new session");
 else CHECK(getters==1 && writes==1 && a.log.mic_blocks==1);
}
int main(void){scenario(true,false,1);scenario(true,true,1);scenario(true,true,UINT32_MAX);scenario(false,false,7);
 printf("PASS %d actual paused-codec-read/session checks\n",checks);return 0;}
'''

flags=[*CC,*SDK,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function','-fsanitize=address,undefined','-DTUP_DCD_ENDPOINT_MAX=8','-DCFG_TUSB_MCU=OPT_MCU_NONE','-DCFG_TUSB_CONFIG_FILE="host_tusb_config.h"']
for name in ['components/usbx/tests/stubs','components/usbx/include','components/usbx','components/usbx/tusb','managed_components/espressif__tinyusb/src']:flags+=['-I'+str(ROOT/name)]
results=[]
def run_case(name, source, kind, *,negative=False, core_text=None, life_text=None, budget=8):
 d=OUT/name;d.mkdir(exist_ok=True);src=d/'test.c';src.write_text(source)
 if core_text is None:core_text=(ROOT/'components/usbx/usbx_core.c').read_text()
 if life_text is None:life_text=(ROOT/'components/usbx/usbx_lifecycle.inc').read_text()
 (d/'usbx_core.c').write_text(core_text);(d/'usbx_lifecycle.inc').write_text(life_text)
 cmd=flags+['-DCFG_TUD_TASK_EVENTS_PER_RUN='+str(budget),'-DUSBX_CORE_SOURCE="'+str(d/'usbx_core.c')+'"',str(src)]
 if kind=='core':cmd+=[str(ROOT/'components/usbx/usbx_video.c'),str(ROOT/'components/usbx/usbx_desc.c')]
 cmd+=['-o',str(d/'test')];(d/'command.json').write_text(json.dumps(cmd,indent=2))
 q=subprocess.run(cmd,capture_output=True,text=True);(d/'compile.log').write_text(q.stdout+q.stderr)
 if q.returncode:raise RuntimeError(name+' compile:\n'+q.stderr)
 try:q=subprocess.run([str(d/'test')],capture_output=True,text=True,timeout=5)
 except subprocess.TimeoutExpired:raise AssertionError(name+' timeout outside expected check')
 (d/'run.log').write_text(q.stdout+q.stderr);ok=(q.returncode!=0) if negative else q.returncode==0
 results.append({'name':name,'negative':negative,'expected':ok,'rc':q.returncode,'log':str(d/'run.log')});print(json.dumps(results[-1]),flush=True)
 if not ok:raise RuntimeError(name+' run:\n'+q.stdout+q.stderr)


run_case('transition',base,'core')
run_case('clock',clock,'clock')
run_case('mic',mic,'mic')
life=(ROOT/'components/usbx/usbx_lifecycle.inc').read_text()
run_case('no-submit-gate',base,'core',negative=True,life_text=life.replace('if (!s.defer_accepting) {','if (false) {',1))
run_case('no-halfinit-cleanup',base,'core',negative=True,life_text=life.replace('    if (tud_inited()) {','    if (false) {',1))
run_case('retry-unbounded',base,'core',negative=True,life_text=life.replace('from != USBX_NONE && stack_start()','from != USBX_NONE && (stack_start() || stack_start())',1))
run_case('clock-no-ungate',clock.replace('dwc2->pcgcctl &= ~(PCGCCTL_STOPPCLK | PCGCCTL_GATEHCLK);','(void)dwc2;',1),'clock',negative=True)
run_case('clock-ignore-reset-failure',clock.replace('    TU_VERIFY(phy_hs_init(dwc2));','    (void)phy_hs_init(dwc2);',1),'clock',negative=True)
run_case('mic-old-getter',mic.replace('        if (a.enabled && a.mic_active && epoch == a.mic_epoch && !a.suspended) {','        tu_fifo_t *unsafe = tud_audio_n_get_ep_in_ff(0); (void)unsafe;\n        if (a.enabled && a.mic_active && epoch == a.mic_epoch && !a.suspended) {',1),'mic',negative=True)
run_case('mic-no-epoch',mic.replace(' && epoch == a.mic_epoch','',1).replace('        uint32_t epoch = a.mic_epoch;','        uint32_t epoch = a.mic_epoch; (void)epoch;',1),'mic',negative=True)
run_case('event-budget-removed',base.replace('#if CFG_TUD_TASK_EVENTS_PER_RUN > 0','#if 0',1),'core',negative=True)
run_case('old-control-dispatch',base,'core',negative=True,life_text=life.replace('vTaskDelay(pdMS_TO_TICKS(DETACH_HOLD_MS));','tud_task_ext(10, false);',1))
markers={'no-submit-gate':'!usbx_defer','no-halfinit-cleanup':'old queue must be deleted','retry-unbounded':'init_count==2','clock-no-ungate':'ungate before PHY/reset','clock-ignore-reset-failure':'bounded lifecycle wait','mic-old-getter':'no FIFO getter after disable','mic-no-epoch':'old codec chunk must not enter','event-budget-removed':'finite event budget','old-control-dispatch':'EXPECTED_STUCK_LEGACY_FLUSH'}
for x in results:
 if x['negative']:assert markers[x['name']] in Path(x['log']).read_text(),x
report={'status':'PASS','cases':results,'source_sha256':{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in [ROOT/'components/usbx/usbx_core.c',ROOT/'components/usbx/usbx_lifecycle.inc',ROOT/'components/usbx/usbx_audio.c',ROOT/'components/usbx/tools/patch_dwc2_lifecycle.py',ROOT/'components/usbx/tusb/usbx_dwc2_lifecycle.inc']},'hardware_IO':False}
(OUT/'result.json').write_text(json.dumps(report,indent=2)+'\n')
