#!/usr/bin/env python3
"""Execute the patched production EOF ISR with bounded-fault and ownership spies."""
from host_compiler import host_cc
from host_sources import camera_stream_inputs
import importlib.util
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build-test/factory-camera/capture-recovery'
OUT.mkdir(parents=True, exist_ok=True)
spec = importlib.util.spec_from_file_location('patch', ROOT / 'tools/patch_camera_stream_buffers.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
text = patch.patch(camera_stream_inputs()['controller'], 'controller')


def function(start):
    offset = text.index(start)
    return text[offset:text.index('\n}', offset) + 2]


production = function('static uint32_t IRAM_ATTR esp_cam_ctlr_dvp_get_recved_size(') + '\n' + function(
    'static IRAM_ATTR bool esp_cam_ctlr_recv_frame_done_isr(')
STUB = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "usbd_camera_capture_recovery.h"
#define IRAM_ATTR
#define ESP_OK 0
#define ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE 64U
#define ESP_ALIGN_UP(a,b) (((a)+(b)-1)&~((b)-1))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define ESP_CACHE_MSYNC_FLAG_DIR_M2C 1
typedef void *gdma_channel_handle_t;
typedef int esp_err_t;
typedef struct {struct {bool abnormal_eof;} flags;} gdma_event_data_t;
typedef struct {uint8_t *buffer; size_t buflen,received_size;} esp_cam_ctlr_trans_t;
typedef struct {
 unsigned ctlr_id; bool pic_format_jpeg,bk_buffer_exposed;
 size_t fb_size_in_bytes; uint8_t *cur_buf,*backup_buffer;
 struct {void *hw;} hal; int dma,base;
 struct {bool (*on_trans_finished)(void*,esp_cam_ctlr_trans_t*,void*);} cbs;
 void *cbs_user_data;
} esp_cam_ctlr_dvp_cam_t;
static struct {unsigned halted_mask,eof_events,abnormal_frames,stop_timeouts,pending_bytes;
 unsigned bytes[8],frames,valid_mask;} factory_dvp_trace;
static size_t received;static unsigned order,starts,finishes,halts;static int stop_error;
static uint8_t a[32],b[32],sink[32];
static unsigned esp_cam_ctlr_dvp_dma_get_recv_size(void *d){(void)d;return received;}
static int esp_cam_ctlr_dvp_dma_stop(void *d){(void)d;assert(order==0);order=1;return stop_error;}
static int esp_cam_ctlr_dvp_start_trans(esp_cam_ctlr_dvp_cam_t *c){
 assert(order==1 && !c->cur_buf);order=2;starts++;c->cur_buf=b;return 0;
}
static void cam_ll_stop(void *hw){(void)hw;assert(order==1);order=2;halts++;}
static int esp_cache_msync(void *p,size_t n,int flags){assert(p&&n&&flags==1);return 0;}
static bool esp_ptr_external_ram(void *p){(void)p;return true;}
static unsigned esp_cam_ctlr_dvp_get_jpeg_size(const uint8_t *p,unsigned n){(void)p;return n;}
static bool finished(void *base,esp_cam_ctlr_trans_t *t,void *ctx){
 (void)base;(void)ctx;assert(order==2 && t->buffer==a);order=3;finishes++;
 assert(t->buflen==640U*480U*2U);
 if(received<t->buflen || received>t->buflen+64U)assert(t->received_size==0);
 else assert(t->received_size==t->buflen);
 return true;
}
static esp_cam_ctlr_dvp_cam_t c;
static gdma_event_data_t event;
static void reset(bool established){
 memset(&c,0,sizeof(c));memset(&factory_dvp_trace,0,sizeof(factory_dvp_trace));
 c.fb_size_in_bytes=640U*480U*2U;c.cur_buf=a;c.backup_buffer=sink;c.cbs.on_trans_finished=finished;
 received=c.fb_size_in_bytes;order=starts=finishes=halts=0;stop_error=0;event.flags.abnormal_eof=false;
 factory_dvp_trace.valid_mask=established?1:0;usbd_camera_capture_recovery_reset(0);
 usbd_camera_capture_recovery_enable(true);
}
'''
TEST = r'''
int main(void){
 reset(false);assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 assert(starts==1 && finishes==1 && !halts && factory_dvp_trace.valid_mask==1);
 static const unsigned missing[]={1,505,1024,256};
 for(unsigned n=0;n<4;n++){
  c.cur_buf=a;order=0;received=c.fb_size_in_bytes-missing[n];
  assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
  assert(!halts && c.cur_buf==b && !factory_dvp_trace.halted_mask && "clean one-KiB tail must rearm");
 }
 c.cur_buf=a;order=0;received=c.fb_size_in_bytes-1U;
 assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 assert(halts==1 && starts==5 && finishes==6 && c.cur_buf==a && factory_dvp_trace.halted_mask==1 && "bounded short run must halt");
 order=0;assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c) && !order);

 reset(true);received=c.fb_size_in_bytes-1025U;
 assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 assert(halts==1 && starts==0 && "large short must halt");
 reset(true);received=c.fb_size_in_bytes+65U;
 assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));assert(halts==1 && !starts);
 reset(true);received=c.fb_size_in_bytes-1U;event.flags.abnormal_eof=true;
 assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 assert(halts==1 && !starts && "abnormal short must halt");
 reset(true);stop_error=-1;received=c.fb_size_in_bytes-1U;
 assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 assert(order==1 && !starts && !finishes && c.cur_buf==a && factory_dvp_trace.stop_timeouts==1);
 reset(true);usbd_camera_capture_recovery_enable(false);received=c.fb_size_in_bytes-1U;
 assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));assert(halts==1 && !starts);
 reset(false);received=100;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));assert(!halts && starts==1);
 reset(true);c.cur_buf=sink;received=c.fb_size_in_bytes-1U;
 assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));assert(starts==1 && !finishes && !halts);
 reset(true);received=c.fb_size_in_bytes-1U;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 c.cur_buf=a;order=0;received=c.fb_size_in_bytes;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));
 c.cur_buf=a;order=0;received=c.fb_size_in_bytes-1U;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&c));assert(!halts);
 assert(!usbd_camera_capture_recover_short(2,false,true,false,false,100,1024));
 assert(!usbd_camera_capture_recover_short(0,true,true,false,false,100,1024));
 char stats[256];int n=usbd_camera_capture_recovery_stats(stats,sizeof(stats));assert(n>0 && n<256);
 puts("PASS production EOF: safe bounded short rearm, invalid-frame rejection,4-fault bound, unsafe-stop ownership, strict control");
 puts(stats);
}
'''
source = OUT / 'isr.c'
source.write_text(STUB + production + TEST)
cc = host_cc()
recovery = ROOT / 'components/usbd_camera/usbd_camera_capture_recovery.c'


def compile_run(implementation, binary):
    subprocess.run([*cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(ROOT / 'components/usbd_camera'),
                    str(source), str(implementation), '-o', str(binary)], check=True)
    return subprocess.run([str(binary)], capture_output=True, text=True)


run = compile_run(recovery, OUT / 'isr')
assert not run.returncode, run.stderr
print(run.stdout, end='')
original = recovery.read_text()
for name, before, after, expected in (
    ('old-tail-limit', '#define SHORT_TOLERANCE 1024U', '#define SHORT_TOLERANCE 256U', 'clean one-KiB tail must rearm'),
    ('large-short', '#define SHORT_TOLERANCE 1024U', '#define SHORT_TOLERANCE 2048U', 'large short must halt'),
    ('abnormal-short', '&& !abnormal_eof &&', '&& ((void)abnormal_eof, true) &&', 'abnormal short must halt'),
    ('unbounded-short', '#define SHORT_RUN_LIMIT 4U', '#define SHORT_RUN_LIMIT 8U', 'bounded short run must halt'),
):
    control = OUT / (name + '.c')
    assert original.count(before) == 1
    control.write_text(original.replace(before, after))
    bad = compile_run(control, OUT / name)
    assert bad.returncode and expected in bad.stderr, bad.stderr
print('PASS4 negative controls: old tail limit, oversized, abnormal and unbounded raw-short recovery remain rejected')
