#!/usr/bin/env python3
"""Check the production UYVY preview's pixels, orientation and memory bounds."""
from host_compiler import host_cc
import os
from pathlib import Path
import subprocess
import sys
import tempfile

COMPONENT = Path(__file__).resolve().parents[2]
TEST = r'''
#include "factory_camera_preview.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static uint16_t gray(unsigned y) {
 unsigned v=(298*(y-16)+128)>>8;
 return (uint16_t)(((v>>3)<<11)|((v>>2)<<5)|(v>>3));
}
int main(void) {
 uint8_t source[32];memset(source,0x80,sizeof(source));
 for(unsigned y=0;y<2;++y)for(unsigned x=0;x<4;++x)source[y*16+x*2+1]=(uint8_t)(32+16*(y*4+x));
 uint16_t guarded[10];for(unsigned i=0;i<10;++i)guarded[i]=0xDEAD;
 assert(factory_camera_preview_convert(source,sizeof(source),4,2,16,guarded+1,8,2,4,false));
 for(unsigned y=0;y<4;++y)for(unsigned x=0;x<2;++x)assert(guarded[1+y*2+x]==gray(32+16*(x*4+3-y)));
 assert(guarded[0]==0xDEAD&&guarded[9]==0xDEAD);
 uint16_t flipped[8];
 assert(factory_camera_preview_convert(source,sizeof(source),4,2,16,flipped,8,2,4,true));
 for(unsigned y=0;y<4;++y)for(unsigned x=0;x<2;++x)assert(flipped[y*2+x]==guarded[1+y*2+1-x]);
 assert(!factory_camera_preview_convert(source,31,4,2,16,flipped,8,2,4,false));
 assert(!factory_camera_preview_convert(source,32,4,2,6,flipped,8,2,4,false));
 assert(!factory_camera_preview_convert(source,32,3,2,16,flipped,8,2,4,false));
 assert(!factory_camera_preview_convert(source,32,4,2,16,flipped,7,2,4,false));
 assert(!factory_camera_preview_convert(source,32,4,2,16,flipped,8,0,4,false));
 assert(!factory_camera_preview_convert(source,32,4,2,16,flipped,8,481,4,false));
 assert(!factory_camera_preview_convert(source,32,UINT32_MAX,2,16,flipped,8,2,4,false));
 assert(!factory_camera_preview_convert(NULL,32,4,2,16,flipped,8,2,4,false));
 const unsigned widths[]={640,1024,1280},heights[]={480,768,720};
 for(unsigned i=0;i<3;++i){
  size_t stride=widths[i]*2+16,bytes=stride*heights[i];uint8_t *data=malloc(bytes);assert(data);
  memset(data,128,bytes);
  for(unsigned y=0;y<heights[i];++y)for(unsigned x=0;x<widths[i];++x)data[y*stride+x*2+1]=(uint8_t)(16+(x+y)%220);
  uint16_t *pixels=malloc((FACTORY_CAMERA_WIDTH*FACTORY_CAMERA_HEIGHT+2)*2);assert(pixels);pixels[0]=pixels[FACTORY_CAMERA_WIDTH*FACTORY_CAMERA_HEIGHT+1]=0xDEAD;
  assert(factory_camera_preview_convert(data,bytes,widths[i],heights[i],(uint32_t)stride,pixels+1,FACTORY_CAMERA_WIDTH*FACTORY_CAMERA_HEIGHT,FACTORY_CAMERA_WIDTH,FACTORY_CAMERA_HEIGHT,false));
  assert(pixels[0]==0xDEAD&&pixels[FACTORY_CAMERA_WIDTH*FACTORY_CAMERA_HEIGHT+1]==0xDEAD);
  assert(!factory_camera_preview_convert(data,bytes-1,widths[i],heights[i],(uint32_t)stride,pixels+1,FACTORY_CAMERA_WIDTH*FACTORY_CAMERA_HEIGHT,FACTORY_CAMERA_WIDTH,FACTORY_CAMERA_HEIGHT,false));
  free(pixels);free(data);
 }
 uint8_t black[]={128,16,128,16},white[]={128,235,128,235},red[]={90,81,240,81};uint16_t pixels[2];
 assert(factory_camera_preview_convert(black,4,2,1,0,pixels,2,1,2,false)&&pixels[0]==0&&pixels[1]==0);
 assert(factory_camera_preview_convert(white,4,2,1,0,pixels,2,1,2,false)&&pixels[0]==0xFFFF&&pixels[1]==0xFFFF);
 assert(factory_camera_preview_convert(red,4,2,1,0,pixels,2,1,2,false)&&(pixels[0]&0xF800)==0xF800&&(pixels[0]&0x7FF)<64);
 return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='factory-preview-') as directory:
    root = Path(directory)
    (root/'test.c').write_text(TEST)
    exe = root/'test'
    compiler = host_cc()
    sdk_flags = ['-isysroot', subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip()] if sys.platform == 'darwin' else []
    subprocess.run([*compiler,*sdk_flags,'-std=c11','-O2','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-I'+str(COMPONENT),str(COMPONENT/'factory_camera_preview.c'),
                    str(root/'test.c'),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
print('Camera preview: PASS (BT.601 colors, rotation, horizontal flip, padded rows, VGA/HD, truncation and canaries; ASan/UBSan)')
