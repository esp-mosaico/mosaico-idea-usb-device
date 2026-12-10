#!/usr/bin/env python3
"""Prove the actual patched DMA descriptor builder bounds every discard write."""
from host_compiler import host_cc
from host_sources import camera_stream_inputs
import hashlib,importlib.util,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[4]
OUT=ROOT/'build-test/factory-camera/stream-buffers-host';OUT.mkdir(parents=True,exist_ok=True)
path=ROOT/'tools/patch_camera_stream_buffers.py';spec=importlib.util.spec_from_file_location('stream_patch',path);patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
inputs=camera_stream_inputs()
for kind,source in inputs.items():
 text=patch.patch(source,kind);(OUT/(kind+'.c')).write_text(text)
 try:patch.patch(source+b' ',kind)
 except ValueError:pass
 else:raise AssertionError('Unreviewed SDK source accepted')
s=(OUT/'dma.c').read_text();start=s.index('static size_t IRAM_ATTR esp_cam_ctlr_dvp_config_dma_desc(');body=s[start:s.index('\n}',start)+2]
STUB=r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#define IRAM_ATTR
#define MIN(a,b) ((a)<(b)?(a):(b))
#define DMA_DESCRIPTOR_BUFFER_OWNER_DMA 1
#define ESP_CAM_CTLR_DVP_DMA_DESC_BUFFER_MAX_SIZE 4095U
typedef struct descriptor {struct {unsigned size,length,err_eof,suc_eof,owner;} dw0;uint8_t *buffer;struct descriptor *next;} esp_cam_ctlr_dvp_dma_desc_t;
static uint8_t *sink;
static bool usbd_camera_discard_is_buffer(const void *p){return p && p==sink;}
'''
TEST=r'''
int main(void){
 uint8_t *normal=malloc(1843200),*storage=aligned_alloc(128,4096+256);assert(normal && storage);
 memset(storage,0x5a,4096+256);sink=storage+128;
 unsigned cases=0;
 for(unsigned alignment=32;alignment<=128;alignment*=2)for(unsigned bytes=alignment;bytes<=1843200;bytes+=alignment*31){
  unsigned chunk=4095U/alignment*alignment,expected=(bytes+chunk-1)/chunk;
  esp_cam_ctlr_dvp_dma_desc_t *nodes=calloc(expected+1,sizeof(*nodes));assert(nodes);
  for(unsigned discard=0;discard<2;discard++){
   uint8_t *base=discard?sink:normal;
   size_t count=esp_cam_ctlr_dvp_config_dma_desc(nodes,base,bytes,chunk);assert(count==expected);
   size_t total=0;
   for(size_t i=0;i<count;i++){
    assert(nodes[i].buffer==base+(discard?0:total));
    assert(nodes[i].dw0.size && nodes[i].dw0.size<=chunk && nodes[i].dw0.size%alignment==0);
    assert(nodes[i].next==(i+1<count?nodes+i+1:NULL));
    assert(nodes[i].dw0.owner==1 && !nodes[i].dw0.length && !nodes[i].dw0.err_eof && !nodes[i].dw0.suc_eof);
    memset(nodes[i].buffer,0x72,nodes[i].dw0.size);total+=nodes[i].dw0.size;
   }
   assert(total==bytes);
   for(unsigned k=0;k<128;k++)assert(storage[k]==0x5a && storage[4096+128+k]==0x5a);
   ++cases;
  }
  free(nodes);
 }
 free(normal);free(storage);printf("PASS %u real DMA descriptor geometries: exact lengths, disjoint MMAPs, bounded discard writes and guards\n",cases);return 0;
}
'''
cc=host_cc();flags=[*cc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
p=OUT/'test.c';p.write_text(STUB+body+TEST);exe=OUT/'test';subprocess.run(flags+[str(p),'-o',str(exe)],check=True);r=subprocess.run([str(exe)],capture_output=True,text=True);assert r.returncode==0,r.stderr;print(r.stdout,end='')
anchor='if (!discard) { buffer += node_size; }';assert body.count(anchor)==1
p=OUT/'unbounded.c';p.write_text(STUB+body.replace(anchor,'(void)discard; buffer += node_size;')+TEST);exe=OUT/'negative';subprocess.run(flags+[str(p),'-o',str(exe)],check=True);n=subprocess.run([str(exe)],capture_output=True,text=True);assert n.returncode,'Unbounded sink negative control passed';print('PASS negative control: advancing beyond discard allocation rejected')
(OUT/'verification.json').write_text(json.dumps({'passed':True,'patch_sha256':hashlib.sha256(path.read_bytes()).hexdigest(),'asan_ubsan':True,'negative_control':'rejected','output':r.stdout.strip()},indent=2)+'\n')
