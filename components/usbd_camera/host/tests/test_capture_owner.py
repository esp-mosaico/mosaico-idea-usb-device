#!/usr/bin/env python3
"""Drive the production capture owner through HALT, drain, cancellation and retry."""
from host_compiler import host_cc
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build-test/factory-camera/capture-owner'
OUT.mkdir(parents=True, exist_ok=True)
camera = (ROOT / 'components/usbd_cam/usbd_cam.c').read_text()
recovery = ROOT / 'components/usbd_camera/usbd_camera_capture_recovery.c'


def function(signature):
    start = camera.index(signature)
    return camera[start:camera.index('\n}', start) + 2] + '\n'


production = '\n'.join(function(signature) for signature in (
    'static bool preview_quiesce(', 'static esp_err_t camera_return_frame(',
    'static esp_err_t return_loans(', 'static esp_err_t real_storage_release(',
    'static bool camera_reserves_needed(', 'static bool live_stop(',
    'static esp_err_t live_start(', 'static bool live_capture_halted(',
    'static void live_capture_recover(', 'static void live_task(',
))
STUB = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <setjmp.h>
#include "usbd_camera_capture_recovery.h"
#include "usbd_camera_preview_budget.h"
#define ESP_OK 0
#define ESP_ERR_TIMEOUT -1
#define ESP_ERR_INVALID_RESPONSE -2
#define ESP_ERR_INVALID_SIZE -3
#define ESP_ERR_INVALID_STATE -4
#define ESP_ERR_INVALID_ARG -5
#define ESP_ERR_NOT_SUPPORTED -6
#define LIVE_DVP_CONTROLLER 0U
#define LIVE_STALL_US 3000000
#define LIVE_RETRY_US 1000000
#define LIVE_CLOSE_RETRY_US 250000
#define REAL_POOL 2
#define LOG_MS 10000
#define USBD_CAMERA_JPEG_CAPACITY (512U*1024U)
#define V4L2_PIX_FMT_UYVY 1U
#define V4L2_PIX_FMT_JPEG 2U
#define PCM_PREVIEW 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define pdTRUE 1
#define pdMS_TO_TICKS(n) (n)
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
#define ESP_RETURN_ON_ERROR(call,...) do {int e_=(call);if(e_!=ESP_OK)return e_;}while(0)
#define ESP_RETURN_ON_FALSE(test,error,...) do {if(!(test))return(error);}while(0)
#define TAG "owner-test"
static void log_message(const char *format,...){(void)format;}
#define ESP_LOGW(tag,...) log_message(__VA_ARGS__)
#define ESP_LOGI(tag,...) log_message(__VA_ARGS__)
typedef int esp_err_t;
typedef void *mosaico_camera_handle_t;
typedef struct {const uint8_t *data;size_t size;uint32_t width,height,pixel_format,bytes_per_line;} mosaico_camera_frame_t;
typedef struct {uint16_t width,height;uint32_t pixel_format;} usbd_camera_sensor_format_t;
typedef struct {uint16_t pid;unsigned count;const char *name;usbd_camera_sensor_format_t formats[2];} usbd_camera_sensor_caps_t;
typedef struct {uint16_t width,height;uint32_t interval_100ns,generation;uint8_t frame_index;bool committed;uint32_t commit_id;} usbx_camera_request_t;
static struct {
 atomic_bool module,page_open,selected,error,live,preparing,flash,flash_requested,capture_rtc_stack,timing_requested;
 atomic_uint clock_requested,phase_requested,rate_requested,raw_buffers_requested;
 atomic_uint clock_active,phase_active,rate_active,raw_buffers_active,capture_width,capture_height,capture_format;
 atomic_uint capture_frames,usb_frames,get_us,analysis_mode;
 atomic_int capture_core,preview_front;void *preview_task;int caps_mux;
 unsigned timing_values[10],timing_sequence;esp_err_t timing_error;
} c;
static struct {
 mosaico_camera_handle_t cam;mosaico_camera_frame_t frame;
 bool streaming,closing,frame_pending,withdrawn,idle_withdrawn,jpeg_reserved,preview_stopping;
 unsigned preview_stop_seq,capture_generation;
 usbd_camera_sensor_caps_t caps;usbd_camera_sensor_format_t source;uint16_t target_w,target_h;
 _Atomic(uint8_t*) jpeg[2];size_t jpeg_cap[2];atomic_bool encoded_loan[2];
 struct {mosaico_camera_frame_t frame;_Atomic(const uint8_t*) pointer;atomic_bool released;bool active;} loans[2];
 int64_t retry_us,close_retry_us,started_us,last_frame_us,log_us,host_bootstrap_us;
 uint32_t frames,host_commit,gets,encodes,encode_max_us;uint64_t get_us,encode_us;
 usbd_camera_preview_budget_t preview_budget;
} live;
static struct {int config_mux;atomic_bool running;atomic_uint stop_seq,stopped_seq,mode_requested,copy_us,process_us;} pv;
static usbx_camera_request_t usb_request;
static bool host_streaming,halt_in_get,stop_after_start;
static unsigned loops,loop_limit,dq_calls,deletes,starts,frees,qbufs,withdrawals,cpu_releases,configured_width,used_generation;
static int qbuf_error,delete_error,cpu_error;
static int64_t clock_us;
static void (*poll_hook)(unsigned);
static jmp_buf escape;
static int64_t esp_timer_get_time(void){return clock_us;}
static bool esp_ptr_in_rtc_dram_fast(const void *p){(void)p;return true;}
static unsigned xPortGetCoreID(void){return 0;}
static void modules_poll(int64_t now){
 (void)now;if(++loops>loop_limit || (stop_after_start && starts))longjmp(escape,1);
 if(poll_hook)poll_hook(loops);
}
static bool prepare_pending(void){return false;}
static unsigned ulTaskNotifyTake(int clear,unsigned ms){assert(clear);clock_us+=(int64_t)ms*1000;return 0;}
static bool usbx_camera_get_request(int n,usbx_camera_request_t *request){assert(n==0);*request=usb_request;return true;}
static bool usbx_camera_streaming(int n){assert(n==0);return host_streaming;}
static void usbx_camera_withdraw(int n){assert(n==0);++withdrawals;++usb_request.generation;}
static void preview_epoch_bump(void){}
static void preview_wake(void){}
static void refresh_if_changed(void){}
static void offer_card(const usbx_camera_request_t *r){(void)r;}
static int usbd_camera_backup_pool_configure(size_t bytes){(void)bytes;return 0;}
static int camera_cpu_acquire(void){return 0;}
static int camera_cpu_release(void){++cpu_releases;return cpu_error;}
static void heap_caps_free(void *p){if(p)++frees;}
static unsigned heap_caps_get_free_size(unsigned caps){(void)caps;return 1000000;}
static unsigned heap_caps_get_largest_free_block(unsigned caps){(void)caps;return 1000000;}
static unsigned esp_psram_get_size(void){return 16000000;}
static const char *esp_err_to_name(int error){(void)error;return "injected";}
static int factory_camera_dvp_diagnostics(char *out,size_t capacity){
 return snprintf(out,capacity,"{\"stop_safe\":1,\"stop_parked\":1,\"pending_bytes\":0}");
}
static int camera_new(bool single){(void)single;live.cam=(void*)1;return 0;}
static bool usbd_camera_capture_clock_set(unsigned n){return n==1;}
static bool usbd_camera_capture_sensor_phase_set(unsigned n){return n==0;}
static bool usbd_camera_capture_sensor_rate_set(unsigned n){return n==25;}
static int usbd_camera_sensor_probe(void *cam,usbd_camera_sensor_caps_t *caps){
 assert(cam);*caps=(usbd_camera_sensor_caps_t){.pid=0xda4a,.count=2,.name="native",
  .formats={{640,480,V4L2_PIX_FMT_UYVY},{1280,720,V4L2_PIX_FMT_UYVY}}};return 0;
}
static void camera_source(const usbx_camera_request_t *r,uint32_t *w,uint32_t *h,uint32_t *format){
 *w=r->committed?r->width:640;*h=r->committed?r->height:480;*format=V4L2_PIX_FMT_UYVY;used_generation=r->generation;
}
static int usbd_camera_sensor_configure(void *cam,uint32_t w,uint32_t h,uint32_t f,size_t bytes){
 assert(cam && h && f==V4L2_PIX_FMT_UYVY && !bytes);configured_width=w;return 0;
}
static int mosaico_camera_open(void *cam){assert(cam);return 0;}
static int mosaico_camera_start_stream(void *cam){
 assert(cam && !live.closing && !live.frame_pending && !live.loans[0].active && !live.loans[1].active);
 ++starts;usbd_camera_capture_recovery_reset(0);return 0;
}
static int mosaico_camera_return_frame(void *cam,const mosaico_camera_frame_t *frame){
 assert(cam && frame);++qbufs;return qbuf_error;
}
static int mosaico_camera_del(void *cam){
 assert(cam && !live.frame_pending && !live.loans[0].active && !live.loans[1].active &&
        !atomic_load(&live.encoded_loan[0]) && !atomic_load(&live.encoded_loan[1]) &&
        atomic_load(&pv.stopped_seq)==live.preview_stop_seq && "delete must follow preview and USB drain");
 ++deletes;return delete_error;
}
static void camera_flash_apply(void){}
static int mosaico_camera_get_frame(void *cam,mosaico_camera_frame_t *frame){
 assert(cam && frame);++dq_calls;clock_us+=1000000;
 if(halt_in_get)assert(usbd_camera_capture_recovery_halt(0,live.capture_generation));
 return ESP_ERR_TIMEOUT;
}
static bool preview_submit(const mosaico_camera_frame_t *f,uint32_t ms){(void)f;(void)ms;return false;}
static void offer_native(const usbx_camera_request_t *r){(void)r;assert(false);}
static int usbd_camera_jpeg_preview_validate(const void *p,size_t bytes,unsigned w,unsigned h){
 (void)p;(void)bytes;(void)w;(void)h;assert(false);return 0;
}
static bool usbd_camera_compact_uyvy(uint8_t *p,size_t n,unsigned w,unsigned h,unsigned stride,size_t *packed){
 (void)p;(void)n;(void)w;(void)h;(void)stride;(void)packed;assert(false);return false;
}
static int encode_real(const mosaico_camera_frame_t *f,const usbx_camera_request_t *r){(void)f;(void)r;assert(false);return 0;}
static int usbd_camera_sensor_timing(void *cam,uint32_t *values){(void)cam;(void)values;assert(false);return 0;}
'''
TEST = r'''
static void reset_case(void){
 memset(&c,0,sizeof(c));memset(&live,0,sizeof(live));memset(&pv,0,sizeof(pv));
 loops=dq_calls=deletes=starts=frees=qbufs=withdrawals=cpu_releases=configured_width=used_generation=0;
 qbuf_error=delete_error=cpu_error=0;halt_in_get=host_streaming=stop_after_start=false;poll_hook=NULL;
 clock_us=10000000;usb_request=(usbx_camera_request_t){.width=640,.height=480,.generation=1};
 atomic_store(&c.selected,true);atomic_store(&c.module,true);atomic_store(&c.page_open,true);
 atomic_store(&c.clock_requested,1);atomic_store(&c.clock_active,1);
 atomic_store(&c.rate_requested,25);atomic_store(&c.rate_active,25);
 atomic_store(&c.raw_buffers_requested,2);atomic_store(&c.raw_buffers_active,2);
 atomic_store(&pv.running,true);
 live.cam=(void*)1;live.streaming=true;live.source=(usbd_camera_sensor_format_t){640,480,V4L2_PIX_FMT_UYVY};
 live.started_us=live.last_frame_us=clock_us;live.caps.pid=0xda4a;
 for(unsigned n=0;n<2;n++){atomic_store(&live.jpeg[n],(uint8_t*)(uintptr_t)(16+n));live.jpeg_cap[n]=512;}
 usbd_camera_capture_recovery_reset(0);live.capture_generation=usbd_camera_capture_recovery_generation(0);
 assert(live.capture_generation);
}
static void run_loops(unsigned limit){loop_limit=limit;if(!setjmp(escape))live_task(NULL);}
static void halt(void){assert(usbd_camera_capture_recovery_halt(0,live.capture_generation));}
static void loans_hold(void){
 c.preview_task=(void*)1;live.loans[0].active=true;
 live.loans[0].frame.data=(const uint8_t*)2;atomic_store(&live.loans[0].pointer,(const uint8_t*)2);
 atomic_store(&live.encoded_loan[1],true);
}
static void loans_release(void){
 atomic_store(&live.loans[0].released,true);atomic_store(&live.encoded_loan[1],false);
 atomic_store(&pv.stopped_seq,atomic_load(&pv.stop_seq));
}
static unsigned cancel_kind;
static void cancel_during_drain(unsigned loop){
 if(loop==2){
  if(cancel_kind==0)atomic_store(&c.selected,false);
  else if(cancel_kind==1)atomic_store(&c.page_open,false);
  else if(cancel_kind==2)atomic_store(&c.module,false);
  else {atomic_store(&c.page_open,false);usb_request.committed=false;++usb_request.generation;}
 }
 if(loop==3)loans_release();
}
static void change_during_drain(unsigned loop){
 if(loop==2){
  atomic_store(&c.page_open,false);
  usb_request=(usbx_camera_request_t){.width=1280,.height=720,.generation=101,.committed=true,.commit_id=8};
 }
 if(loop==3)loans_release();
}
int main(void){
 reset_case();halt();run_loops(1);
 assert(!dq_calls && deletes==1 && !live.cam && !live.capture_generation && !live.closing &&
        "confirmed HALT must stop before DQBUF");
 assert(live.retry_us==11000000 && frees==2 && withdrawals==1);

 reset_case();halt_in_get=true;run_loops(1);
 assert(dq_calls==1 && deletes==1 && !live.cam && clock_us==11000000 &&
        "HALT in blocked DQBUF must bypass three-second gate after first timeout");
 assert(live.retry_us==12000000);

 reset_case();run_loops(2);
 assert(dq_calls==2 && !deletes && live.cam && !live.closing && "ordinary timeout must retain three-second gate");
 reset_case();run_loops(3);assert(dq_calls==3 && deletes==1 && "ordinary timeout must stop at original deadline");

 reset_case();unsigned old=live.capture_generation;halt();usbd_camera_capture_recovery_reset(0);
 live.capture_generation=usbd_camera_capture_recovery_generation(0);run_loops(1);
 assert(dq_calls==1 && !deletes && "historical HALT must not stop new stream");
 assert(!usbd_camera_capture_recovery_halted(0,old));
 reset_case();old=live.capture_generation;usbd_camera_capture_recovery_reset(0);
 assert(usbd_camera_capture_recovery_halt(0,usbd_camera_capture_recovery_generation(0)));
 live.capture_generation=old;run_loops(1);
 assert(dq_calls==1 && !deletes && "owner must match exact capture generation");
 reset_case();live.capture_generation=0;assert(!live_capture_halted());
 reset_case();halt();live.streaming=false;assert(!live_capture_halted());
 live.streaming=true;live.cam=NULL;assert(!live_capture_halted());

 for(unsigned held=0;held<3;held++){
  reset_case();
  if(held==0)c.preview_task=(void*)1;
  else if(held==1)live.loans[0].active=true;
  else atomic_store(&live.encoded_loan[1],true);
  halt();run_loops(10);
  assert(!dq_calls && !deletes && !starts && !frees && live.cam && live.closing &&
         "each undrained preview, native USB or encoded USB loan must independently retain resources");
 }
 reset_case();loans_hold();halt();run_loops(10);
 assert(!dq_calls && !deletes && !starts && !frees && live.cam && live.closing && live.loans[0].active &&
        atomic_load(&live.encoded_loan[1]) && "undrained preview or USB loan must retain all resources");
 /* The local-only path first withdraws the idle USB picture; checked stop
  * then issues its own single withdrawal. Closing retries add neither. */
 assert(withdrawals==2);

 for(cancel_kind=0;cancel_kind<4;cancel_kind++){
  reset_case();
  if(cancel_kind==3){
   usb_request.committed=true;usb_request.commit_id=live.host_commit=1;live.host_bootstrap_us=clock_us+8000000;
  }
  loans_hold();halt();poll_hook=cancel_during_drain;run_loops(60);
  assert(!dq_calls && deletes==1 && !starts && !live.cam && !live.closing &&
         "cancelled selection, page, module or USB generation must not reopen after drain");
 }
 reset_case();loans_hold();halt();poll_hook=change_during_drain;stop_after_start=true;run_loops(100);
 assert(deletes==1 && starts==1 && configured_width==1280 && used_generation==101 &&
        live.source.width==1280 && live.target_w==1280 && live.target_h==720 &&
        live.capture_generation==usbd_camera_capture_recovery_generation(0) &&
        !live_capture_halted() && "retry must re-read latest USB generation and format after checked drain");
 assert(clock_us>=11000000 && "HALT retry must preserve original one-second backoff");

 reset_case();live.frame_pending=true;qbuf_error=-10;halt();live_capture_recover(ESP_ERR_INVALID_SIZE);
 assert(live.cam && live.closing && live.frame_pending && !deletes && !frees && !starts &&
        "failed frame return must retain owner and buffers");
 reset_case();live.loans[0].active=true;atomic_store(&live.loans[0].released,true);qbuf_error=-10;
 halt();live_capture_recover(ESP_ERR_INVALID_SIZE);
 assert(live.cam && live.closing && live.loans[0].active && !deletes && !frees && !starts &&
        "failed USB loan return must retain owner and buffers");
 reset_case();delete_error=-10;halt();live_capture_recover(ESP_ERR_INVALID_SIZE);
 assert(live.cam && live.closing && !frees && !starts && live.capture_generation);
 reset_case();cpu_error=-10;halt();live_capture_recover(ESP_ERR_INVALID_SIZE);
 assert(!live.cam && live.closing && !frees && !starts);
 puts("PASS production capture owner: HALT before/inside DQBUF, original stall/backoff, exact generation, checked preview/USB drain, cancellation, new request and failed teardown");
}
'''


def run(code, implementation, name):
    path = OUT / (name + '.c')
    path.write_text(STUB + code + TEST)
    binary = OUT / name
    subprocess.run([*host_cc(), '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(ROOT / 'components/usbd_camera'),
                    str(path), str(implementation), '-o', str(binary)], check=True)
    result = subprocess.run([str(binary)], capture_output=True, text=True)
    (OUT / (name + '.log')).write_text(result.stdout + result.stderr)
    return result


positive = run(production, recovery, 'owner')
assert not positive.returncode, positive.stderr
print(positive.stdout, end='')
preget = '''        if (live_capture_halted()) {
            live_capture_recover(ESP_ERR_INVALID_SIZE);
            continue;
        }'''
assert production.count(preget) == 1
wrong_generation = OUT / 'wrong-generation-recovery.c'
original = recovery.read_text()
before = '== (generation | CAPTURE_HALTED);'
assert original.count(before) == 1
wrong_generation.write_text(original.replace(before, '& CAPTURE_HALTED;'))
controls = [
    ('missing-preget', production.replace(preget, ''), recovery, 'confirmed HALT must stop before DQBUF'),
    ('missing-error-halt', production.replace('if (!live_capture_halted() && !live.frame_pending &&',
                                            'if (!live.frame_pending &&'), recovery,
     'HALT in blocked DQBUF must bypass three-second gate after first timeout'),
    ('wrong-generation', production, wrong_generation, 'owner must match exact capture generation'),
    ('skip-loan-drain', production.replace('if (err == ESP_OK && (pending || !preview_stopped))',
                                          'if (err == ESP_OK && ((void)pending, (void)preview_stopped, false))'),
     recovery, 'delete must follow preview and USB drain'),
    ('ignore-selection', production.replace('bool wanted = atomic_load(&c.selected) && atomic_load(&c.module)',
                                            'bool wanted = atomic_load(&c.module)'), recovery,
     'cancelled selection, page, module or USB generation must not reopen after drain'),
]
for name, code, implementation, expected in controls:
    assert code != production or implementation != recovery, name
    result = run(code, implementation, name)
    assert result.returncode and expected in result.stderr, (name, result.stdout, result.stderr)
    print('PASS negative control: ' + name)
(OUT / 'verification.json').write_text(json.dumps({
    'passed': True, 'actual_functions': ['live_task', 'live_start', 'live_stop', 'preview_quiesce',
                                      'camera_return_frame', 'return_loans', 'live_capture_recover'],
    'asan_ubsan': True, 'negative_controls_rejected': [row[0] for row in controls],
    'stdout': positive.stdout,
}, indent=2) + '\n')
