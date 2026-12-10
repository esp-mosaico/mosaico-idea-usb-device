#!/usr/bin/env python3
"""Compare compact display pixels and legacy cells against the factory stage."""
from host_compiler import host_cc
from pathlib import Path
import json
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build-test/factory-camera/preview-display'
OUT.mkdir(parents=True, exist_ok=True)
COMP = ROOT / 'components/usbd_camera'
TEST = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "factory_camera_preview.h"
#include "usbd_camera_preview_packet.h"
static unsigned cases;
static uint32_t rng=0x123453ae;
static uint8_t random_byte(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return (uint8_t)rng;}
static void check(unsigned w,unsigned h,unsigned pad,bool flip){
 const unsigned sw=480,sh=360,dw=320,dh=240;
 size_t stride=w*2+pad,bytes=stride*h;
 uint8_t *raw=malloc(bytes);assert(raw);
 for(size_t i=0;i<bytes;i++)raw[i]=random_byte();
 uint16_t *full=malloc(sw*sh*2);assert(full);
 assert(factory_camera_preview_convert(raw,bytes,w,h,stride,full,sw*sh,sw,sh,flip));
 size_t cap=usbd_camera_preview_packet_size(w,h,sw,sh);
 uint8_t *storage=aligned_alloc(128,cap+256);assert(storage);memset(storage,0xa5,cap+256);
 uint8_t *packet=storage+128;
 assert(usbd_camera_preview_packet_copy(raw,bytes,w,h,stride,packet,cap,sw,sh,flip));
 free(raw); /* The camera owner has returned its frame. */
 uint16_t pixel=0;
 assert(!usbd_camera_preview_packet_sample(packet,cap-1,w,h,sw,sh,0,0,&pixel));
 assert(!usbd_camera_preview_packet_sample(packet,cap,w,h,sw,sh,sw,0,&pixel));
 assert(!usbd_camera_preview_packet_sample(packet,cap,w,h,sw,sh,0,sh,&pixel));
 assert(!usbd_camera_preview_packet_sample(packet,cap,w,h,sw,sh,0,0,NULL));
 for(unsigned y=0;y<sh;y+=7)for(unsigned x=0;x<sw;x+=9){
  assert(usbd_camera_preview_packet_sample(packet,cap,w,h,sw,sh,x,y,&pixel));
  assert(pixel==full[y*sw+x]);
 }
 assert(!usbd_camera_preview_packet_decode_display(packet,cap-1,w,h,sw,sh,dw,dh));
 assert(!usbd_camera_preview_packet_decode_display(packet+1,cap-1,w,h,sw,sh,dw,dh));
 assert(!usbd_camera_preview_packet_decode_display(packet,cap,w,h,sw,sh,0,dh));
 assert(!usbd_camera_preview_packet_decode_display(packet,cap,w,h,sw,sh,sw+1,dh));
 /* Large source rows may leave no disjoint compact scratch; fallback cannot
  * modify input because the old full decoder must still consume it. */
 uint8_t *saved=malloc(cap);assert(saved);memcpy(saved,packet,cap);
 bool compact=usbd_camera_preview_packet_decode_display(packet,cap,w,h,sw,sh,dw,dh);
 if(w==2048){assert(!compact);assert(!memcmp(packet,saved,cap));}
 else{
  assert(compact);
  const uint16_t *result=(const uint16_t *)packet;
  for(unsigned y=0;y<dh;y++)for(unsigned x=0;x<dw;x++)
   assert(result[y*dw+x]==full[(y*sh/dh)*sw+x*sw/dw]);
 }
 for(size_t i=0;i<128;i++)assert(storage[i]==0xa5&&packet[cap+i]==0xa5);
 free(saved);free(storage);free(full);++cases;
}
int main(void){
 const unsigned shape[][2]={{640,480},{1280,720},{320,240},{480,640},{2048,1536}};
 for(unsigned s=0;s<5;s++)for(unsigned flip=0;flip<2;flip++)for(unsigned pad=0;pad<=32;pad+=16)
  check(shape[s][0],shape[s][1],pad,flip);
 printf("PASS %u compact preview cases: exact factory downsample, legacy cell pixels, immutable fallback and buffer canaries\n",cases);
}
'''
(OUT/'test.c').write_text(TEST)
flags=[*host_cc(),'-std=c11','-O2','-g','-Wall','-Wextra','-Werror',
       '-fsanitize=address,undefined','-I'+str(COMP)]
source=COMP/'usbd_camera_preview_packet.c'
def run(path,name):
    exe=OUT/name
    subprocess.run(flags+[str(path),str(COMP/'factory_camera_preview.c'),str(OUT/'test.c'),'-o',str(exe)],check=True)
    return subprocess.run([str(exe)],capture_output=True,text=True)
r=run(source,'display');assert not r.returncode,r.stderr;print(r.stdout,end='')
text=source.read_text()
anchor='uint32_t logical_y = y * sh / dh;';assert text.count(anchor)==1
p=OUT/'wrong-composed-sample.c';p.write_text(text.replace(anchor,'uint32_t logical_y = (y * sh / dh + 1U) % sh;'))
n=run(p,'wrong-sample');assert n.returncode,'Wrong composed sample passed'
anchor='if (offset < g.raw_bytes || offset < bytes)';assert text.count(anchor)==1
p=OUT/'overlapping-scratch.c';p.write_text(text.replace(anchor,'if (false)'))
n=run(p,'overlap');assert n.returncode,'Overlapping scratch passed'
print('PASS negative controls: changed sampling and overlapping raw/RGB scratch rejected')
(OUT/'verification.json').write_text(json.dumps({'passed':True,'asan_ubsan':True,'cases':30,
    'pixel_reference':'factory full480x360 then unchanged320x240 nearest-neighbor publication',
    'negative_controls':['wrong composed sampling rejected','overlapping scratch rejected']},indent=2)+'\n')
