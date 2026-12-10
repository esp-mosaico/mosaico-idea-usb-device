#!/usr/bin/env python3
"""Prove packets preserve factory pixels and never retain borrowed source memory."""
from host_compiler import host_cc
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4]
OUT=ROOT/"build-test/factory-camera/preview-packet-host"
OUT.mkdir(parents=True,exist_ok=True)
TEST=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "factory_camera_preview.h"
#include "usbd_camera_preview_packet.h"
static uint32_t seed=0x12345;
static unsigned cases;
static unsigned callbacks;
static uint32_t random32(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static bool transpose(const uint16_t *src,uint16_t *dst,uint32_t w,uint32_t h,void *context){
 assert((const uint8_t *)(dst+(size_t)w*h)<=(const uint8_t *)src);
 ++callbacks;
 if(context){memset(dst,0xa7,(size_t)w*h*2);return false;}
 for(uint32_t y=0;y<h;y++)for(uint32_t x=0;x<w;x++)dst[(size_t)y*w+x]=src[(size_t)x*h+y];
 return true;
}
static void check(unsigned w,unsigned h,unsigned ow,unsigned oh,unsigned pad,bool flip){
 size_t stride=w*2U+pad,bytes=stride*h,pixels=(size_t)ow*oh;
 size_t page=(size_t)sysconf(_SC_PAGESIZE),mapped=(bytes+page-1)/page*page;
 uint8_t *base=mmap(NULL,mapped+2*page,PROT_NONE,MAP_PRIVATE|MAP_ANON,-1,0);assert(base!=MAP_FAILED);
 uint8_t *source=base+page+mapped-bytes;assert(!mprotect(base+page,mapped,PROT_READ|PROT_WRITE));
 for(size_t i=0;i<bytes;i++)source[i]=(uint8_t)random32();
 assert(!mprotect(base+page,mapped,PROT_READ));
 uint16_t *reference=malloc(pixels*2);assert(reference);
 bool valid=factory_camera_preview_convert(source,bytes,w,h,(uint32_t)stride,reference,pixels,ow,oh,flip);
 size_t capacity=usbd_camera_preview_packet_size(w,h,ow,oh);
 assert((capacity!=0)==valid);
 if(valid){
  uint8_t *storage=aligned_alloc(128,(capacity+256+127)/128*128);assert(storage);memset(storage,0xa5,capacity+256);uint8_t *packet=storage+128;
  assert(!usbd_camera_preview_packet_copy(source,bytes-1,w,h,(uint32_t)stride,packet,capacity,ow,oh,flip));
  assert(!usbd_camera_preview_packet_copy(source,bytes,w,h,(uint32_t)stride,packet,capacity-1,ow,oh,flip));
  assert(!usbd_camera_preview_packet_copy(source,bytes,w,h,(uint32_t)stride,source,capacity,ow,oh,flip));
  assert(usbd_camera_preview_packet_copy(source,bytes,w,h,(uint32_t)stride,packet,capacity,ow,oh,flip));
  uint8_t *saved=malloc(capacity);assert(saved);memcpy(saved,packet,capacity);
  /* Camera ownership is returned now. Any deferred source read faults. */
  assert(!mprotect(base+page,mapped,PROT_NONE));
  assert(!usbd_camera_preview_packet_decode(packet,capacity-1,w,h,ow,oh));
  assert(!usbd_camera_preview_packet_decode(packet+1,capacity-1,w,h,ow,oh));
  assert(usbd_camera_preview_packet_decode(packet,capacity,w,h,ow,oh));
  assert(!memcmp(packet,reference,pixels*2));
  for(unsigned path=0;path<3;path++){
   memcpy(packet,saved,capacity);
   assert(!usbd_camera_preview_packet_decode_split(packet,capacity-1,w,h,ow,oh,NULL,NULL));
   assert(!usbd_camera_preview_packet_decode_split(packet+1,capacity-1,w,h,ow,oh,NULL,NULL));
   assert(usbd_camera_preview_packet_decode_split(packet,capacity,w,h,ow,oh,path?transpose:NULL,path==2?packet:NULL));
   assert(!memcmp(packet,reference,pixels*2));
  }
  for(size_t i=0;i<128;i++)assert(storage[i]==0xa5 && packet[capacity+i]==0xa5);
  free(saved);free(storage);
 }
 free(reference);assert(!munmap(base,mapped+2*page));++cases;
}
int main(void){
 const unsigned shapes[][4]={{640,480,480,360},{1280,720,480,360},{480,640,448,320},{2048,1536,480,360},{4096,4096,480,360},{2,1,3,7},{6,7,17,11},{32,24,1,1},{16,16,16,16}};
 for(unsigned i=0;i<sizeof(shapes)/sizeof(shapes[0]);i++)for(unsigned flip=0;flip<2;flip++)for(unsigned pad=0;pad<=32;pad+=32)check(shapes[i][0],shapes[i][1],shapes[i][2],shapes[i][3],pad,flip);
 for(unsigned i=0;i<1200;i++)check(2*(1+random32()%64),1+random32()%128,1+random32()%96,1+random32()%96,2*(random32()%17),random32()&1);
 assert(!usbd_camera_preview_packet_size(0,480,480,360));
 assert(!usbd_camera_preview_packet_size(641,480,480,360));
 assert(!usbd_camera_preview_packet_size(640,0,480,360));
 assert(!usbd_camera_preview_packet_size(640,480,481,360));
 assert(callbacks>2000);
 printf("PASS%u exact factory comparisons across legacy, tiled, callback and failed-callback paths; source inaccessible after copy; packet canaries intact\n",cases);
 return 0;
}
'''
test=OUT/"test.c";test.write_text(TEST)
component=ROOT/"components/usbd_camera";source=component/"usbd_camera_preview_packet.c"
cc=host_cc()
flags=[*cc,"-std=c11","-O2","-g","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-omit-frame-pointer","-I"+str(component)]
exe=OUT/"packet-test"
subprocess.run(flags+[str(source),str(component/"factory_camera_preview.c"),str(test),"-o",str(exe)],check=True)
p=subprocess.run([str(exe)],capture_output=True,text=True);assert p.returncode==0,p.stderr
print(p.stdout,end="")
negative=OUT/"missing-transpose.c";text=source.read_text();anchor="size_t next = (at % oh) * ow + at / oh;";assert text.count(anchor)==1;negative.write_text(text.replace(anchor,"size_t next = at;"))
exe=OUT/"negative-test";subprocess.run(flags+[str(negative),str(component/"factory_camera_preview.c"),str(test),"-o",str(exe)],check=True)
n=subprocess.run([str(exe)],capture_output=True,text=True);assert n.returncode!=0,"Missing-transpose negative control passed"
print("PASS negative control: wrong preview mapping rejected")
negative=OUT/"missing-split-transpose.c";anchor="output[(size_t)y * ow + x] = columns[(size_t)x * oh + y];";assert text.count(anchor)==1;negative.write_text(text.replace(anchor,"output[(size_t)y * ow + x] = columns[(size_t)x * oh + y] ^ 1U;"))
exe=OUT/"negative-split-test";subprocess.run(flags+[str(negative),str(component/"factory_camera_preview.c"),str(test),"-o",str(exe)],check=True)
n=subprocess.run([str(exe)],capture_output=True,text=True);assert n.returncode!=0,"Wrong split-transpose negative control passed"
print("PASS negative control: corrupted tiled fallback rejected")
(OUT/"verification.json").write_text(json.dumps({"passed":True,"source_sha256":hashlib.sha256(source.read_bytes()).hexdigest(),"reference_sha256":hashlib.sha256((component/"factory_camera_preview.c").read_bytes()).hexdigest(),"asan_ubsan":True,"negative_control":"rejected","output":p.stdout.strip()},indent=2)+"\n")
