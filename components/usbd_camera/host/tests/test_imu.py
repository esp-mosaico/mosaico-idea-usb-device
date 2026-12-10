#!/usr/bin/env python3
"""Probe actual screen-space IMU mapping in flat and upright poses."""
from host_compiler import host_cc
from pathlib import Path
import os
import subprocess
import tempfile

TEST = r'''
#include "factory_imu.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static const int16_t still[3]={0,0,0};
static void at(factory_imu_t *imu,const int16_t a[3],unsigned ms,int16_t *x,int16_t *y){factory_imu_update(imu,a,still,ms,x,y);assert(*x>=2&&*x<=36&&*y>=2&&*y<=36);}
int main(void){
 const int16_t flat[]={0,0,1000},upright[]={0,1000,0};
 const int16_t left[]={-500,0,866},right[]={500,0,866};
 const int16_t front[]={0,500,866},back[]={0,-500,866};
 const int16_t upright_front[]={0,866,500},upright_back[]={0,866,-500};
 factory_imu_t imu={0};int16_t x,y;
 at(&imu,flat,1000,&x,&y);assert(x==19&&y==19);
 at(&imu,left,2000,&x,&y);assert(x<10&&abs(y-19)<=1);
 at(&imu,right,3000,&x,&y);assert(x>28&&abs(y-19)<=1);
 at(&imu,front,4000,&x,&y);assert(y>28&&abs(x-19)<=1);
 at(&imu,back,5000,&x,&y);assert(y<10&&abs(x-19)<=1);
 memset(&imu,0,sizeof(imu));at(&imu,upright,6000,&x,&y);assert(x==19&&y==19);
 at(&imu,upright_front,7000,&x,&y);assert(y<10&&abs(x-19)<=1);
 at(&imu,upright_back,8000,&x,&y);assert(y>28&&abs(x-19)<=1);
 // Picking up a flat-started device requires an explicit new fixed center.
 memset(&imu,0,sizeof(imu));at(&imu,flat,10000,&x,&y);
 for(unsigned t=10050;t<=14000;t+=50)at(&imu,upright,t,&x,&y);
 assert(y>=35);imu.centered=false;imu.initialized=false;
 at(&imu,upright,14050,&x,&y);assert(x==19&&y==19);
 for(unsigned t=14100;t<=17000;t+=50)at(&imu,upright_front,t,&x,&y);
 assert(y<10);
 for(unsigned t=17050;t<=20000;t+=50)at(&imu,upright_back,t,&x,&y);
 assert(y>28);
 const int16_t diagonal[]={700,500,500};at(&imu,diagonal,9000,&x,&y);assert((x-19)*(x-19)+(y-19)*(y-19)<=324);
 // A pitch/roll wrap must not send the bubble across the display.
 memset(&imu,0,sizeof(imu));const int16_t before[]={0,17,-1000},after[]={0,-17,-1000};
 at(&imu,before,10000,&x,&y);at(&imu,after,11000,&x,&y);assert(abs(y-19)<=2);
 factory_camera_motion_t camera={0};const int16_t gentle[]={30,0,0},rapid[]={0,180,0};
 assert(factory_imu_camera_motion(&camera,true,flat,still,1000)==0);
 assert(factory_imu_camera_motion(&camera,true,flat,gentle,1050)==1);
 assert(factory_imu_camera_motion(&camera,true,flat,still,1150)==1);
 assert(factory_imu_camera_motion(&camera,true,flat,still,1350)==0);
 assert(factory_imu_camera_motion(&camera,true,flat,rapid,1400)==2);
 assert(factory_imu_camera_motion(&camera,true,flat,still,1500)==2);
 assert(factory_imu_camera_motion(&camera,true,flat,still,1700)==0);
 assert(factory_imu_camera_motion(&camera,true,front,still,1750)==2);
 assert(factory_imu_camera_motion(&camera,false,front,still,1760)==0);
 assert(factory_imu_camera_motion(&camera,true,front,still,1770)==0);
 memset(&camera,0,sizeof(camera));
 assert(factory_imu_camera_motion(&camera,true,flat,rapid,UINT32_MAX-100)==2);
 assert(factory_imu_camera_motion(&camera,true,flat,still,30)==2);
 assert(factory_imu_camera_motion(&camera,true,flat,still,200)==0);
 return 0;
}
'''
component = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='factory-imu-') as directory:
 root=Path(directory);(root/'test.c').write_text(TEST)
 subprocess.run([*host_cc(),'-fsanitize=address,undefined','-fno-omit-frame-pointer','-std=c11','-O2','-Wall','-Wextra','-Werror','-I'+str(component),str(component/'factory_imu.c'),str(root/'test.c'),'-lm','-o',str(root/'test')],check=True)
 subprocess.run([str(root/'test')],check=True)
print('IMU contract: PASS (flat/upright front/back, left/right, first-pose center, radial bounds, angle wrap)')
