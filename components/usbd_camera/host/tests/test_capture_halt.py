#!/usr/bin/env python3
"""Run the production DMA stop/EOF handshake across stop failures and restarts."""
from host_compiler import host_cc
from host_sources import camera_stream_inputs, patcher
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build-test/factory-camera/capture-halt'
OUT.mkdir(parents=True, exist_ok=True)
patch = patcher('patch_camera_stream_buffers')
inputs = camera_stream_inputs()
controller = patch.patch(inputs['controller'], 'controller')
dma = patch.patch(inputs['dma'], 'dma')
recovery = (ROOT / 'components/usbd_camera/usbd_camera_capture_recovery.c').read_text()


def function(text, signature):
    start = text.index(signature)
    return text[start:text.index('\n}', start) + 2] + '\n'


stop = function(dma, 'esp_err_t IRAM_ATTR esp_cam_ctlr_dvp_dma_stop(')
eof = function(controller, 'static uint32_t IRAM_ATTR esp_cam_ctlr_dvp_get_recved_size(')
eof += function(controller, 'static IRAM_ATTR bool esp_cam_ctlr_recv_frame_done_isr(')
STUB = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "usbd_camera_capture_recovery.h"
#define IRAM_ATTR
#define CONFIG_IDF_TARGET_ESP32S31 1
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE -1
#define ESP_ERR_TIMEOUT -2
#define ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE 64U
#define ESP_CACHE_MSYNC_FLAG_DIR_M2C 1
#define ESP_ALIGN_UP(a,b) (((a)+(b)-1)&~((b)-1))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define GDMA_LL_AXI_GROUP_START_ID 1
typedef void *gdma_channel_handle_t;
typedef int esp_err_t;
typedef struct {void *dma_chan;} esp_cam_ctlr_dvp_dma_t;
typedef struct {struct {bool abnormal_eof;} flags;} gdma_event_data_t;
typedef struct {uint8_t *buffer;size_t buflen,received_size;} esp_cam_ctlr_trans_t;
typedef struct {
 unsigned ctlr_id;bool pic_format_jpeg,bk_buffer_exposed;
 size_t fb_size_in_bytes;uint8_t *cur_buf,*backup_buffer;
 struct {void *hw;} hal;esp_cam_ctlr_dvp_dma_t dma;int base;
 struct {bool (*on_trans_finished)(void*,esp_cam_ctlr_trans_t*,void*);} cbs;
 void *cbs_user_data;
} esp_cam_ctlr_dvp_cam_t;
typedef struct {unsigned val;} reg_t;
static struct {struct {struct {reg_t in_conf0,in_link1,in_state,infifo_status;} conf;} in[3];
 reg_t infifo_status1_chn[3],wresp_cnt,rresp_cnt;} hw;
#define AXI_DMA_LL_GET_HW(n) (&hw)
static struct {unsigned halted_mask,eof_events,abnormal_frames,stop_timeouts,pending_bytes;
 unsigned bytes[8],frames,valid_mask,stop_parked,stop_safe;} factory_dvp_trace;
static unsigned order,dma_stops,dma_resets,cam_stops,starts,finished_frames,timeout_regs,delays;
static unsigned race,entry_generation;
static bool parked,safe,aborted;
static int stop_error,reset_error,group_error,group_id,channel_id;
static size_t received;
static uint8_t frame[32],next_frame[32],sink[32];
static esp_cam_ctlr_dvp_cam_t camera;
static gdma_event_data_t event;
static int gdma_stop(void *channel){
 (void)channel;assert(order==0);order=1;++dma_stops;
 if(race==1)usbd_camera_capture_recovery_reset(camera.ctlr_id);
 return stop_error;
}
static int gdma_get_group_channel_id(void *channel,int *group,int *number){
 (void)channel;*group=group_id;*number=channel_id;return group_error;
}
static void axi_dma_ll_rx_abort(void *registers,int channel,bool on){
 (void)registers;assert(channel==0 && order==1);aborted=on;
}
static bool axi_dma_ll_rx_is_desc_fsm_idle(void *registers,int channel){
 (void)registers;(void)channel;return parked;
}
static bool axi_dma_ll_rx_is_reset_avail(void *registers,int channel){
 (void)registers;(void)channel;return safe;
}
static int gdma_reset(void *channel){(void)channel;++dma_resets;return reset_error;}
static void factory_camera_dvp_stop_state(unsigned p,unsigned s,unsigned reset){
 (void)reset;factory_dvp_trace.stop_parked=p;factory_dvp_trace.stop_safe=s;
}
static void factory_camera_dvp_stop_registers(unsigned channel,unsigned config,unsigned link,
 unsigned state,unsigned fifo,unsigned fifo1,unsigned writes,unsigned reads){
 (void)channel;(void)config;(void)link;(void)state;(void)fifo;(void)fifo1;(void)writes;(void)reads;++timeout_regs;
}
static void esp_rom_delay_us(unsigned n){assert(n==1);++delays;}
static size_t esp_cam_ctlr_dvp_dma_get_recv_size(void *object){(void)object;return received;}
static void cam_ll_stop(void *registers){
 (void)registers;assert(order==1 && !aborted && safe && (parked || (dma_resets && !reset_error)));
 assert(!usbd_camera_capture_recovery_halted(camera.ctlr_id,entry_generation) && "HALT must follow CAM stop");
 order=2;++cam_stops;
 if(race==2)usbd_camera_capture_recovery_reset(camera.ctlr_id);
}
static int esp_cam_ctlr_dvp_start_trans(esp_cam_ctlr_dvp_cam_t *c){
 assert(order==1 && !c->cur_buf && !aborted);order=2;++starts;c->cur_buf=next_frame;return 0;
}
static int esp_cache_msync(void *buffer,size_t bytes,int flags){assert(buffer && bytes && flags==1);return 0;}
static bool esp_ptr_external_ram(void *buffer){(void)buffer;return true;}
static unsigned esp_cam_ctlr_dvp_get_jpeg_size(const uint8_t *buffer,unsigned bytes){(void)buffer;return bytes;}
static bool finished(void *base,esp_cam_ctlr_trans_t *trans,void *context){
 (void)base;(void)context;assert(order==2 && trans->buffer==frame && trans->received_size==0);
 if(!race)assert(usbd_camera_capture_recovery_halted(camera.ctlr_id,entry_generation));
 if(race==3)usbd_camera_capture_recovery_reset(camera.ctlr_id);
 ++finished_frames;return true;
}
'''
TEST = r'''
static void reset_case(void){
 memset(&camera,0,sizeof(camera));memset(&factory_dvp_trace,0,sizeof(factory_dvp_trace));
 camera.fb_size_in_bytes=640U*480U*2U;camera.cur_buf=frame;camera.backup_buffer=sink;
 camera.cbs.on_trans_finished=finished;factory_dvp_trace.valid_mask=1;
 received=camera.fb_size_in_bytes-1701U;
 order=dma_stops=dma_resets=cam_stops=starts=finished_frames=timeout_regs=delays=race=0;
 parked=safe=true;aborted=false;stop_error=reset_error=group_error=0;group_id=1;channel_id=0;
 event.flags.abnormal_eof=false;
 usbd_camera_capture_recovery_reset(0);entry_generation=usbd_camera_capture_recovery_generation(0);
 assert(entry_generation && !usbd_camera_capture_recovery_halted(0,entry_generation));
}
int main(void){
 assert(!usbd_camera_capture_recovery_generation(0));
 assert(!usbd_camera_capture_recovery_halt(0,0) && !usbd_camera_capture_recovery_halted(0,0));
 assert(!usbd_camera_capture_recovery_generation(2));
 assert(!usbd_camera_capture_recovery_halt(2,1) && !usbd_camera_capture_recovery_halted(2,1));
 reset_case();assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(dma_stops==1 && cam_stops==1 && !starts && finished_frames==1 && !dma_resets);
 assert(usbd_camera_capture_recovery_halted(0,entry_generation) && "parked stop must publish current HALT");
 unsigned old=entry_generation;usbd_camera_capture_recovery_reset(0);
 assert(!usbd_camera_capture_recovery_halted(0,old) && "new run must clear historical HALT");
 assert(!usbd_camera_capture_recovery_halt(0,old) && "old ISR must not label new run");
 assert(!usbd_camera_capture_recovery_halted(0,usbd_camera_capture_recovery_generation(0)));
 assert(!usbd_camera_capture_recovery_halt(1,usbd_camera_capture_recovery_generation(0)));

 reset_case();parked=false;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(dma_resets==1 && cam_stops==1 && usbd_camera_capture_recovery_halted(0,entry_generation) &&
        "safe nonparked stop requires successful reset before HALT");
 reset_case();parked=false;reset_error=-10;
 assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(dma_resets==1 && !cam_stops && !starts && !finished_frames && camera.cur_buf==frame &&
        !usbd_camera_capture_recovery_halted(0,entry_generation) && "failed reset must retain ownership without HALT");
 reset_case();parked=false;safe=false;
 assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(delays==200 && timeout_regs==1 && aborted && !cam_stops && !dma_resets && camera.cur_buf==frame &&
        factory_dvp_trace.pending_bytes==received && !usbd_camera_capture_recovery_halted(0,entry_generation) &&
        "unsafe pending transaction must not publish HALT");
 reset_case();stop_error=-10;
 assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(!cam_stops && !starts && camera.cur_buf==frame && !usbd_camera_capture_recovery_halted(0,entry_generation));
 reset_case();group_error=-10;assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(!cam_stops && !usbd_camera_capture_recovery_halted(0,entry_generation));
 reset_case();group_id=0;assert(!esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
 assert(!cam_stops && !usbd_camera_capture_recovery_halted(0,entry_generation));

 for(unsigned phase=1;phase<=3;phase++){
  reset_case();race=phase;assert(esp_cam_ctlr_recv_frame_done_isr(NULL,&event,&camera));
  unsigned current=usbd_camera_capture_recovery_generation(0);
  assert(current!=entry_generation && !usbd_camera_capture_recovery_halted(0,current) &&
         !usbd_camera_capture_recovery_halted(0,entry_generation) && "cross-start ISR publication must stay stale");
 }
 /* Seed only the private atomic storage to exercise the real exhaustion code
  * without executing a billion restarts. No production test hook is needed. */
 atomic_store(&capture_state[0],CAPTURE_GENERATION_MASK-1U);
 usbd_camera_capture_recovery_reset(0);old=usbd_camera_capture_recovery_generation(0);
 assert(old==CAPTURE_GENERATION_MASK && usbd_camera_capture_recovery_halt(0,old));
 usbd_camera_capture_recovery_reset(0);
 for(unsigned n=0;n<4;n++){
  assert(!usbd_camera_capture_recovery_generation(0) && !usbd_camera_capture_recovery_halt(0,old) &&
         !usbd_camera_capture_recovery_halt(0,1) && !usbd_camera_capture_recovery_halted(0,old) &&
         "exhausted generations must never recycle an ABA token");
  usbd_camera_capture_recovery_reset(0);
 }
 puts("PASS production DMA/EOF: parked, checked reset, unsafe/pending/reset failure, ISR restart races, wrong controller, zero and ABA exhaustion");
}
'''


def run(implementation, stop_body, eof_body, name):
    path = OUT / (name + '.c')
    path.write_text(STUB + implementation + '\n' + stop_body + eof_body + TEST)
    binary = OUT / name
    subprocess.run([*host_cc(), '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(ROOT / 'components/usbd_camera'),
                    str(path), '-o', str(binary)], check=True)
    result = subprocess.run([str(binary)], capture_output=True, text=True)
    (OUT / (name + '.log')).write_text(result.stdout + result.stderr)
    return result


positive = run(recovery, stop, eof, 'halt')
assert not positive.returncode, positive.stderr
print(positive.stdout, end='')
controls = [
    ('stale-token', recovery, stop,
     eof.replace('ctlr->ctlr_id, capture_generation);',
                 'ctlr->ctlr_id, usbd_camera_capture_recovery_generation(ctlr->ctlr_id));\n        (void)capture_generation;'),
     'cross-start ISR publication must stay stale'),
    ('unsafe-stop', recovery, stop.replace('if (safe) {', 'if (true) {'), eof,
     'safe && (parked || (dma_resets && !reset_error))'),
    ('reset-failure', recovery, stop.replace('if (ret != ESP_OK) { return ret; }\n                factory_camera',
                                           'if (ret != ESP_OK) { ret = ESP_OK; }\n                factory_camera'), eof,
     'safe && (parked || (dma_resets && !reset_error))'),
    ('wrap-recycle', recovery.replace('? CAPTURE_EXHAUSTED : generation + 1U;', '? 1U : generation + 1U;'),
     stop, eof, 'exhausted generations must never recycle an ABA token'),
    ('before-cam-stop', recovery, stop,
     eof.replace('        cam_ll_stop(ctlr->hal.hw);',
                 '        (void)usbd_camera_capture_recovery_halt(ctlr->ctlr_id, capture_generation);\n        cam_ll_stop(ctlr->hal.hw);'),
     'HALT must follow CAM stop'),
]
for name, implementation, stop_body, eof_body, expected in controls:
    assert (implementation, stop_body, eof_body) != (recovery, stop, eof), name
    result = run(implementation, stop_body, eof_body, name)
    assert result.returncode and expected in result.stderr, (name, result.stdout, result.stderr)
    print('PASS negative control: ' + name)
(OUT / 'verification.json').write_text(json.dumps({
    'passed': True, 'actual_functions': ['esp_cam_ctlr_dvp_dma_stop', 'esp_cam_ctlr_recv_frame_done_isr',
                                      'usbd_camera_capture_recovery_reset', 'usbd_camera_capture_recovery_halt'],
    'asan_ubsan': True, 'negative_controls_rejected': [row[0] for row in controls],
    'stdout': positive.stdout,
}, indent=2) + '\n')
