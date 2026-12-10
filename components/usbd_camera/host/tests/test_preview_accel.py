#!/usr/bin/env python3
"""Fault-inject the production PPA wrapper without emulating the hardware ISA."""
from host_compiler import host_cc
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4]
OUT=ROOT/'build-test/factory-camera/preview-accel-host'
OUT.mkdir(parents=True,exist_ok=True)
STUBS={
'esp_err.h':'#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL 1\n#define ESP_ERR_INVALID_STATE 2\n',
'esp_log.h':'#define ESP_LOGI(tag,...) ((void)(tag))\n#define ESP_LOGW(tag,...) ((void)(tag))\n#define ESP_LOGE(tag,...) ((void)(tag))\n',
'esp_heap_caps.h':'#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_8BIT 2\nvoid *heap_caps_aligned_alloc(size_t,size_t,unsigned);\nvoid heap_caps_free(void *);\n',
'driver/ppa.h':'''#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct ppa_client_t *ppa_client_handle_t;
typedef struct {unsigned oper_type,max_pending_trans_num,data_burst_length;} ppa_client_config_t;
typedef struct {const void *buffer;uint32_t pic_w,pic_h,block_w,block_h,srm_cm;} in_t;
typedef struct {void *buffer;uint32_t buffer_size,pic_w,pic_h,srm_cm;} out_t;
typedef struct {in_t in;out_t out;unsigned rotation_angle;float scale_x,scale_y;bool mirror_x,mirror_y;unsigned mode;} ppa_srm_oper_config_t;
#define PPA_OPERATION_SRM 1
#define PPA_DATA_BURST_LENGTH_32 32
#define PPA_SRM_COLOR_MODE_RGB565 1
#define PPA_SRM_ROTATION_ANGLE_90 90
#define PPA_TRANS_MODE_BLOCKING 1
esp_err_t ppa_register_client(const ppa_client_config_t *,ppa_client_handle_t *);
esp_err_t ppa_unregister_client(ppa_client_handle_t);
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t,const ppa_srm_oper_config_t *);
'''}
for name,content in STUBS.items():
 p=OUT/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(content)
TEST=r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "driver/ppa.h"
#include "usbd_camera_preview_accel.h"
static unsigned scenario,registered,operations,closes,corrupt;
void *heap_caps_aligned_alloc(size_t a,size_t n,unsigned caps){(void)caps;return aligned_alloc(a,n);}
void heap_caps_free(void *p){free(p);}
esp_err_t ppa_register_client(const ppa_client_config_t *c,ppa_client_handle_t *h){
 assert(c->oper_type==PPA_OPERATION_SRM && c->max_pending_trans_num==1);++registered;
 if(scenario==1)return ESP_FAIL;
 *h=(ppa_client_handle_t)(uintptr_t)1;return ESP_OK;
}
esp_err_t ppa_unregister_client(ppa_client_handle_t h){assert(h==(ppa_client_handle_t)(uintptr_t)1);return ++closes==1?ESP_ERR_INVALID_STATE:ESP_OK;}
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t h,const ppa_srm_oper_config_t *c){
 assert(h==(ppa_client_handle_t)(uintptr_t)1);++operations;
 assert(c->scale_x==1.0f && c->scale_y==1.0f && c->rotation_angle==90);
 assert(c->in.srm_cm==PPA_SRM_COLOR_MODE_RGB565 && c->out.srm_cm==PPA_SRM_COLOR_MODE_RGB565 && c->mode==PPA_TRANS_MODE_BLOCKING);
 assert(c->in.pic_h==c->out.pic_w && c->in.pic_w==c->out.pic_h);
 size_t n=(size_t)c->out.pic_w*c->out.pic_h;
 assert((const uint8_t *)c->in.buffer+n*2<=(const uint8_t *)c->out.buffer || (const uint8_t *)c->out.buffer+n*2<=(const uint8_t *)c->in.buffer);
 if(scenario==3 && n>512)return ESP_FAIL;
 const uint16_t *src=c->in.buffer;uint16_t *dst=c->out.buffer;
 for(unsigned y=0;y<c->out.pic_h;y++)for(unsigned x=0;x<c->out.pic_w;x++)dst[(size_t)y*c->out.pic_w+x]=src[(size_t)x*c->out.pic_h+y];
 /* The first mirrored orientation is intentionally wrong. */
 if(c->mirror_x || scenario==2 || corrupt)dst[n-1]^=1;
 return ESP_OK;
}
int main(int argc,char **argv){
 assert(argc==2);scenario=(unsigned)atoi(argv[1]);
 size_t page=(size_t)sysconf(_SC_PAGESIZE),n=64*64;
 uint16_t *src=mmap(NULL,n*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANON,-1,0);assert(src!=MAP_FAILED);
 for(size_t i=0;i<n;i++)src[i]=(uint16_t)(i*6197);
 assert(!mprotect(src,n*2,PROT_READ));
 uint8_t *map=mmap(NULL,n*2+2*page,PROT_NONE,MAP_PRIVATE|MAP_ANON,-1,0);assert(map!=MAP_FAILED);
 uint16_t *dst=(uint16_t *)(map+page);assert(!mprotect(dst,n*2,PROT_READ|PROT_WRITE));
 assert(!usbd_camera_preview_accel_transpose(src,dst+1,64,64,NULL));assert(!registered);
 bool ok=usbd_camera_preview_accel_transpose(src,dst,64,64,NULL);
 unsigned d[3];usbd_camera_preview_accel_diagnostics(d);
 if(scenario){assert(!ok && d[0]==2 && d[1]==0);}
 else{
  assert(ok && d[0]==1 && d[1]==1 && !d[2]);
  for(unsigned y=0;y<64;y++)for(unsigned x=0;x<64;x++)assert(dst[y*64+x]==src[x*64+y]);
  corrupt=1;assert(!usbd_camera_preview_accel_transpose(src,dst,64,64,&scenario));
  usbd_camera_preview_accel_diagnostics(d);assert(d[0]==2 && d[1]==1 && d[2]==1);
 }
 unsigned previous=operations;assert(!usbd_camera_preview_accel_transpose(src,dst,64,64,NULL));assert(operations==previous);
 if(scenario!=1){assert(usbd_camera_preview_accel_close()==ESP_ERR_INVALID_STATE);assert(usbd_camera_preview_accel_close()==ESP_OK);assert(closes==2);}
 assert(usbd_camera_preview_accel_close()==ESP_OK);
 assert(!munmap(src,n*2));assert(!munmap(map,n*2+2*page));
 puts("PASS PPA exactness/error/ownership scenario");return 0;
}
'''
(OUT/'test.c').write_text(TEST)
source=ROOT/'components/usbd_camera/usbd_camera_preview_accel.c'
flags=[*host_cc(),'-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-DUSBD_CAMERA_PPA=1','-I'+str(OUT),'-I'+str(source.parent)]
exe=OUT/'test'
subprocess.run(flags+[str(source),str(OUT/'test.c'),'-o',str(exe)],check=True)
for scenario in range(4):subprocess.run([str(exe),str(scenario)],check=True)
negative=OUT/'unchecked.c';text=source.read_text();anchor='!exact(source, destination, width, height)';assert text.count(anchor)==1;negative.write_text(text.replace(anchor,'false'))
exe=OUT/'negative';subprocess.run(flags+[str(negative),str(OUT/'test.c'),'-o',str(exe)],check=True)
r=subprocess.run([str(exe),'0'],capture_output=True,text=True);assert r.returncode,'Unchecked wrong-pixel control passed'
print('PASS negative control: missing exactness check rejected')
(OUT/'verification.json').write_text(json.dumps({'passed':True,'source_sha256':hashlib.sha256(source.read_bytes()).hexdigest(),'asan_ubsan':True,'fault_scenarios':4,'negative_control':'rejected'},indent=2)+'\n')
