#!/usr/bin/env python3
"""Exercise actual reserve/lease code with allocation failure and concurrent borrowers."""
from host_compiler import host_cc
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / "build-test/factory-camera/capture-pool-host"
OUT.mkdir(parents=True, exist_ok=True)
INC = OUT / "include"
(INC / "freertos").mkdir(parents=True, exist_ok=True)
(INC / "esp_err.h").write_text("typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_ERR_NO_MEM 0x101\n#define ESP_ERR_INVALID_ARG 0x102\n#define ESP_ERR_INVALID_STATE 0x103\n")
(INC / "esp_attr.h").write_text("#define IRAM_ATTR\n")
(INC / "esp_heap_caps.h").write_text("#include <stddef.h>\n#include <stdint.h>\n#define MALLOC_CAP_DMA 8U\n#define MALLOC_CAP_SPIRAM 1024U\n#define MALLOC_CAP_INTERNAL 2048U\n#define MALLOC_CAP_8BIT 4U\n#define MALLOC_CAP_CACHE_ALIGNED 8192U\nvoid *heap_caps_aligned_alloc(size_t,size_t,uint32_t);\nvoid heap_caps_free(void *);\n")
(INC / "freertos/FreeRTOS.h").write_text("#include <pthread.h>\ntypedef pthread_mutex_t portMUX_TYPE;\n#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER\n#define portENTER_CRITICAL(p) pthread_mutex_lock(p)\n#define portEXIT_CRITICAL(p) pthread_mutex_unlock(p)\n")
TEST = r'''
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbd_camera_capture_pool.h"
#include "esp_heap_caps.h"
#define CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)
static unsigned allocations, frees, active, fail_at;
static bool fail, inject;
void *heap_caps_aligned_alloc(size_t alignment,size_t size,uint32_t caps) {
 assert(alignment && !(alignment & (alignment-1)) && size && (caps&MALLOC_CAP_SPIRAM));
 if(fail || (fail_at && allocations+1==fail_at))return NULL;
 if(inject){inject=false;assert(usbd_camera_backup_alloc(64,1024,CAPS)==NULL);assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);}
 void *p=NULL;assert(posix_memalign(&p,alignment,size)==0);++allocations;++active;return p;
}
void heap_caps_free(void *p){if(p){assert(active);--active;++frees;free(p);}}
static void *borrow(void *unused){(void)unused;return usbd_camera_backup_alloc(64,640U*480U*2U,CAPS);}
int main(void){
 const size_t hd=1280U*720U*2U,vga=640U*480U*2U;
 assert(usbd_camera_backup_pool_configure(0)==ESP_OK && !active);
 void *normal=usbd_camera_backup_alloc(64,4096,CAPS);assert(normal && active==1);usbd_camera_backup_free(normal);assert(!active);
 assert(usbd_camera_backup_pool_configure(hd+1)==ESP_ERR_INVALID_ARG);
 assert(usbd_camera_backup_pool_configure(2U*1024U*1024U+128)==ESP_ERR_INVALID_ARG);
 fail=true;assert(usbd_camera_backup_pool_configure(hd)==ESP_ERR_NO_MEM && !active && !usbd_camera_backup_pool_capacity());fail=false;
 inject=true;assert(usbd_camera_backup_pool_configure(hd)==ESP_OK && active==2 && usbd_camera_backup_pool_capacity()==hd);
 unsigned count=allocations;
 void *first=usbd_camera_backup_alloc(64,hd,CAPS);assert(first && !((uintptr_t)first & 127U));memset(first,0x5a,hd);
 assert(usbd_camera_backup_alloc(64,vga,CAPS)==NULL);
 assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);
 assert(usbd_camera_backup_pool_configure(hd)==ESP_ERR_INVALID_STATE);
 usbd_camera_backup_free(first);assert(active==2 && usbd_camera_backup_pool_capacity()==hd);
 for(unsigned n=0;n<100;n++){
  size_t requested=n%2?vga:hd;void *p=usbd_camera_backup_alloc(64,requested,CAPS);assert(p==first);
  const unsigned char *bytes=p;assert(bytes[0]==0x5a && bytes[requested-1]==0x5a);usbd_camera_backup_free(p);
 }
 assert(allocations==count && active==2);
 assert(!usbd_camera_backup_alloc(64,hd+128,CAPS));
 assert(!usbd_camera_backup_alloc(256,vga,CAPS));
 assert(!usbd_camera_backup_alloc(3,vga,CAPS));
 assert(!usbd_camera_backup_alloc(64,vga,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
 fail=true;assert(usbd_camera_backup_pool_configure(2U*1024U*1024U)==ESP_ERR_NO_MEM);fail=false;
 assert(usbd_camera_backup_pool_capacity()==hd && active==2);
 fail_at=allocations+2;assert(usbd_camera_backup_pool_configure(2U*1024U*1024U)==ESP_ERR_NO_MEM);fail_at=0;
 assert(usbd_camera_backup_pool_capacity()==hd && active==2);
 for(unsigned round=0;round<50;round++){
  pthread_t threads[8];for(unsigned i=0;i<8;i++)assert(!pthread_create(&threads[i],NULL,borrow,NULL));
  unsigned winners=0;void *winner=NULL;
  for(unsigned i=0;i<8;i++){void *p=NULL;assert(!pthread_join(threads[i],&p));if(p){winner=p;++winners;}}
  assert(winners==1 && winner==first);assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);usbd_camera_backup_free(winner);
 }
 /* Two MMAPs must never alias; the sink cannot be exposed as a frame. */
 const uint32_t video_caps=MALLOC_CAP_8BIT|MALLOC_CAP_SPIRAM|MALLOC_CAP_CACHE_ALIGNED;
 void *mm0=usbd_camera_stream_alloc(64,hd,video_caps),*mm1=usbd_camera_stream_alloc(64,hd,video_caps);
 assert(mm0==first && mm1 && mm0!=mm1 && active==2);
 void *second=mm1;
 usbd_camera_backup_free(mm0);usbd_camera_backup_free(mm1);
 fail=true;
 for(unsigned n=0;n<100;n++){
  size_t bytes=n%2?hd:vga;
  mm0=usbd_camera_stream_alloc(64,bytes,video_caps);mm1=usbd_camera_stream_alloc(64,bytes,video_caps);
  assert(mm0==first && mm1==second && active==2);
  assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);
  usbd_camera_backup_free(mm0);assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);usbd_camera_backup_free(mm1);
 }
 fail=false;
 mm0=usbd_camera_stream_alloc(64,hd,video_caps);mm1=usbd_camera_stream_alloc(64,hd,video_caps);
 fail=true;assert(!usbd_camera_discard_alloc(64,hd,CAPS));fail=false;
 void *sink=usbd_camera_discard_alloc(64,hd,CAPS);assert(sink && sink!=mm0 && sink!=mm1 && active==3);
 assert(usbd_camera_discard_is_buffer(sink) && !usbd_camera_discard_is_buffer(mm0) && !usbd_camera_discard_is_buffer(NULL));
 assert(usbd_camera_discard_sync_bytes(sink,hd)==4096 && usbd_camera_discard_sync_bytes(mm0,hd)==hd);
 assert(!usbd_camera_discard_alloc(64,hd,CAPS));
 memset(sink,0xa8,4096);assert(((unsigned char *)mm0)[0]==0x5a);
 usbd_camera_backup_free(mm0);usbd_camera_backup_free(mm1);assert(active==3);
 assert(usbd_camera_backup_pool_configure(0)==ESP_ERR_INVALID_STATE);
 usbd_camera_discard_free(sink);assert(active==2 && !usbd_camera_discard_is_buffer(sink));
 assert(!usbd_camera_discard_alloc(64,2U*1024U*1024U+128U,CAPS));
 sink=usbd_camera_discard_alloc(64,2U*1024U*1024U,CAPS);assert(sink && usbd_camera_discard_is_buffer(sink));
 usbd_camera_discard_free(sink);assert(active==2 && !usbd_camera_discard_is_buffer(sink));
 assert(usbd_camera_backup_pool_configure(0)==ESP_OK && !active && allocations==frees && !usbd_camera_backup_pool_capacity());
 void *fallback=usbd_camera_discard_alloc(64,8192,CAPS);assert(fallback && !usbd_camera_discard_is_buffer(fallback));
 assert(usbd_camera_discard_sync_bytes(fallback,8192)==8192);usbd_camera_discard_free(fallback);assert(!active);
 usbd_camera_backup_free(NULL);
 puts("PASS capture reserve: VGA/HD reuse, failed resize retention, checked teardown, 400 concurrent borrow attempts");
 return 0;
}
'''
source = ROOT / "components/usbd_camera/usbd_camera_capture_pool.c"
test = OUT / "test.c"
test.write_text(TEST)
flags = [*host_cc(), "-fsanitize=address,undefined", "-std=c11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-pthread", "-I"+str(INC), "-I"+str(source.parent)]
exe = OUT / "capture-pool-test"
subprocess.run(flags + [str(source), str(test), "-o", str(exe)], check=True)
result = subprocess.run([str(exe)], capture_output=True, text=True)
assert result.returncode == 0, result.stderr
print(result.stdout, end="")
negative = OUT / "allows-overlapping-backup.c"
text = source.read_text()
assert text.count("bool valid = !pool.leases && size") == 1
negative.write_text(text.replace("bool valid = !pool.leases && size", "bool valid = size"))
negative_exe = OUT / "allows-overlapping-backup"
subprocess.run(flags + [str(negative), str(test), "-o", str(negative_exe)], check=True)
failed = subprocess.run([str(negative_exe)], capture_output=True, text=True)
assert failed.returncode != 0, "Overlapping-backup negative control was accepted"
print("PASS negative control: overlapping driver backup loans rejected")
negative = OUT / "allows-overlapping-mmap.c"
anchor = "if (!(pool.leases & (1U << i)))"
assert text.count(anchor) == 1
negative.write_text(text.replace(anchor, "if (true)"))
negative_exe = OUT / "allows-overlapping-mmap"
subprocess.run(flags + [str(negative), str(test), "-o", str(negative_exe)], check=True)
failed = subprocess.run([str(negative_exe)], capture_output=True, text=True)
assert failed.returncode != 0, "Overlapping-MMAP negative control was accepted"
print("PASS negative control: overlapping raw MMAP loans rejected")

(OUT / "verification.json").write_text(json.dumps({"passed": True, "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(), "negative_control": "rejected", "asan_ubsan": True, "result": result.stdout.strip()}, indent=2)+"\n")
