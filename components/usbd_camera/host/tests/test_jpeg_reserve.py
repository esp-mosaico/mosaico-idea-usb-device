#!/usr/bin/env python3
"""Exercise the production native JPEG reserve under loan and allocation faults."""
from host_compiler import host_cc
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4];OUT=ROOT/'build-test/factory-camera/jpeg-reserve-host';OUT.mkdir(parents=True,exist_ok=True)
s=(ROOT/'components/usbd_cam/usbd_cam.c').read_text();a=s.index('static esp_err_t real_storage_release(');b=s.index('\nstatic bool camera_reserves_needed(',a);storage=s[a:b]
a=s.index('static int encoder_buffer(');b=s.index('\nstatic esp_err_t encode_real(',a);encoder=s[a:b]
STUB=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#define REAL_POOL 2
#define REAL_JPEG_CAP (512U*1024U)
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 1
#define ESP_ERR_NO_MEM 2
static struct {_Atomic(uint8_t *) jpeg[REAL_POOL];size_t jpeg_cap[REAL_POOL];atomic_bool encoded_loan[REAL_POOL];bool jpeg_reserved;} live;
static unsigned allocations,frees,active,fail_at;
static void *usbd_jpeg_alloc(size_t size,bool output,size_t *capacity){assert(output);if(fail_at==allocations+1)return NULL;uint8_t *p=malloc(size);assert(p);++allocations;++active;if(capacity)*capacity=size;memset(p,0x5a,size);return p;}
static void heap_caps_free(void *p){if(p){assert(active);--active;++frees;free(p);}}
'''
TEST=r'''
int main(void){
 assert(real_storage_reserve()==ESP_OK && live.jpeg_reserved && active==2 && allocations==2);
 uint8_t *first=live.jpeg[0],*second=live.jpeg[1];assert(first!=second);
 atomic_store(&live.encoded_loan[1],true);
 assert(real_storage_release()==ESP_ERR_INVALID_STATE && active==2 && live.jpeg[0]==first && live.jpeg[1]==second);
 assert(real_storage_reserve()==ESP_ERR_INVALID_STATE && allocations==2);
 atomic_store(&live.encoded_loan[1],false);
 fail_at=allocations+1;
 for(unsigned n=0;n<100;n++){
  assert(real_storage_reserve()==ESP_OK && live.jpeg[0]==first && live.jpeg[1]==second);
  int k=encoder_buffer(n%2?REAL_JPEG_CAP:128U*1024U);assert(k>=0);
  assert(live.jpeg_cap[k]>=REAL_JPEG_CAP && live.jpeg[k][0]==0x5a && live.jpeg[k][REAL_JPEG_CAP-1]==0x5a);
  assert(real_storage_release()==ESP_ERR_INVALID_STATE && active==2);
  atomic_store(&live.encoded_loan[k],false);
 }
 assert(allocations==2);
 assert(real_storage_release()==ESP_OK && active==0 && !live.jpeg_reserved);
 fail_at=allocations+2;
 assert(real_storage_reserve()==ESP_ERR_NO_MEM && active==1 && !live.jpeg_reserved);
 first=live.jpeg[0];assert(first && !live.jpeg[1]);fail_at=0;
 assert(real_storage_reserve()==ESP_OK && active==2 && live.jpeg[0]==first && live.jpeg_reserved);
 atomic_store(&live.encoded_loan[0],true);atomic_store(&live.encoded_loan[1],true);
 assert(encoder_buffer(REAL_JPEG_CAP)==-1 && allocations==4);
 atomic_store(&live.encoded_loan[0],false);atomic_store(&live.encoded_loan[1],false);
 assert(real_storage_release()==ESP_OK && real_storage_release()==ESP_OK && !active && frees==allocations);
 puts("PASS native JPEG reserve: no hot-path allocation, 100 VGA/HD reuses, partial allocation retry, occupied/failed teardown retention");return 0;
}
'''
flags=[*host_cc(),'-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
p=OUT/'test.c';p.write_text(STUB+storage+encoder+TEST);exe=OUT/'test';subprocess.run(flags+[str(p),'-o',str(exe)],check=True);r=subprocess.run([str(exe)],capture_output=True,text=True);assert r.returncode==0,r.stderr;print(r.stdout,end='')
anchor='if (atomic_load(&live.encoded_loan[k]))';assert storage.count(anchor)==2
p=OUT/'free-loaned.c';p.write_text(STUB+storage.replace(anchor,'if (false)',1)+encoder+TEST);exe=OUT/'negative';subprocess.run(flags+[str(p),'-o',str(exe)],check=True);n=subprocess.run([str(exe)],capture_output=True,text=True);assert n.returncode,'Freeing an occupied JPEG reserve was accepted';print('PASS negative control: freeing a USB-owned JPEG rejected')
(OUT/'verification.json').write_text(json.dumps({'passed':True,'production_extract_sha256':hashlib.sha256((storage+encoder).encode()).hexdigest(),'asan_ubsan':True,'reuses':100,'negative_control':'rejected'},indent=2)+'\n')
