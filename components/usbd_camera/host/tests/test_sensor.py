#!/usr/bin/env python3
import hashlib
from host_compiler import host_cc
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / "build-test/factory-camera/native-sensor-host"
OUT.mkdir(parents=True, exist_ok=True)
include = OUT / 'include'
include.mkdir(exist_ok=True)
(include/'esp_err.h').write_text('typedef int esp_err_t;\n')
(include/'mosaico_module_camera.h').write_text('typedef struct mosaico_camera_t *mosaico_camera_handle_t;\n')
extension = (ROOT/'components/usbd_camera/usbd_camera_sensor.inc').read_text()
production = re.sub(r'^#include[^\n]*\n', '', extension, flags=re.M)
STUBS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "usbd_camera_sensor.h"
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_LOGE(...) ((void)0)
#define V4L2_PIX_FMT_JPEG 0x4745504aU
#define V4L2_PIX_FMT_UYVY 0x59565955U
#define V4L2_PIX_FMT_YUYV 0x56595559U
#define CAMERA_MAX_BUFFER_COUNT 8
#define ESP_VIDEO_DVP_DEVICE_NAME "/dev/video2"
#define O_RDWR 2
#define portMAX_DELAY 0xffffffffU
typedef enum {ESP_CAM_SENSOR_PIXFORMAT_JPEG,ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,
              ESP_CAM_SENSOR_PIXFORMAT_YUV422_YUYV,ESP_CAM_SENSOR_PIXFORMAT_RGB565_LE} esp_cam_sensor_output_format_t;
#define ESP_CAM_SENSOR_DVP 1
typedef struct {esp_cam_sensor_output_format_t format;int port;uint16_t width,height;const void *regs;uint8_t fps;} esp_cam_sensor_format_t;
typedef struct {uint16_t pid;} esp_cam_sensor_id_t;
struct v4l2_sensor_format_enum {unsigned index;esp_cam_sensor_format_t format;};
struct v4l2_format {int type;struct {struct {unsigned width,height,pixelformat,sizeimage;}pix;}fmt;};
#define V4L2_BUF_TYPE_VIDEO_CAPTURE 1
#define VIDIOC_ENUM_SENSOR_FMT 101
#define VIDIOC_G_SENSOR_FMT 102
#define VIDIOC_S_SENSOR_FMT 103
#define VIDIOC_G_FMT 104
struct mosaico_camera_t {
 bool video_initialized,opened,streaming;int fd;void *lock,*buffers[CAMERA_MAX_BUFFER_COUNT];
 unsigned outstanding;
 esp_cam_sensor_id_t sensor_id;
 struct {uint32_t width,height,pixel_format;unsigned buffer_count,frame_timeout_ms;}config;
};
static unsigned checks;
static unsigned vga_rate = 25;
unsigned usbd_camera_capture_sensor_rate(void){return vga_rate;}
#define CHECK(ok) do {++checks;if(!(ok)){fprintf(stderr,"line%d: %s\n",__LINE__,#ok);abort();}}while(0)
static bool mutex_held,fd_open,lease_held;
static unsigned opens,closes,sets,capacity_sets;
static bool close_error,format_error,mismatch,id_error;
static uint16_t sensor_pid;
static esp_cam_sensor_format_t table[32],current;
static unsigned table_count;
static uint32_t cap_width,cap_height;
static size_t cap_bytes;
static unsigned count_outstanding_buffers(mosaico_camera_handle_t c){return c->outstanding;}
static int xSemaphoreTake(void *lock,unsigned wait){CHECK(lock&&wait==portMAX_DELAY&&!mutex_held);mutex_held=true;return 1;}
static void xSemaphoreGive(void *lock){CHECK(lock&&mutex_held);mutex_held=false;}
static int open(const char *name,int flags){
 CHECK(mutex_held&&lease_held&&!strcmp(name,ESP_VIDEO_DVP_DEVICE_NAME)&&flags==O_RDWR&&!fd_open);
 ++opens;fd_open=true;return 17;
}
static int close(int fd){CHECK(mutex_held&&fd==17&&fd_open);++closes;if(close_error)return -1;fd_open=false;return 0;}
static int camera_get_sensor_id(int fd,esp_cam_sensor_id_t *id){CHECK(mutex_held&&fd==17&&fd_open);if(id_error)return ESP_FAIL;id->pid=sensor_pid;return 0;}
static const char *camera_sensor_name(uint16_t pid){CHECK(pid==0x364c||pid==0xda4a);return pid==0x364c?"OV3640":"SC101IOT";}
static size_t usbd_camera_jpeg_capacity_get(uint32_t w,uint32_t h){return w==cap_width&&h==cap_height?cap_bytes:0;}
static int usbd_camera_jpeg_capacity_set(uint32_t w,uint32_t h,size_t cap){
 CHECK(mutex_held&&cap<=USBD_CAMERA_JPEG_CAPACITY&&!(cap%128));++capacity_sets;
 cap_width=w;cap_height=h;cap_bytes=cap;return 0;
}
static uint32_t native_fourcc(esp_cam_sensor_output_format_t f){
 return f==ESP_CAM_SENSOR_PIXFORMAT_JPEG?V4L2_PIX_FMT_JPEG:
        f==ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY?V4L2_PIX_FMT_UYVY:V4L2_PIX_FMT_YUYV;
}
typedef struct {uint32_t regaddr,value;} esp_cam_sensor_reg_val_t;
#define ESP_CAM_SENSOR_IOC_G_REG 200
static unsigned timing_reads,timing_fail_at;
static int sensor_register_access(int fd,unsigned id,esp_cam_sensor_reg_val_t *reg){
 CHECK(mutex_held&&fd_open&&fd==17&&id==ESP_CAM_SENSOR_IOC_G_REG);
 ++timing_reads;if(timing_fail_at==timing_reads)return ESP_FAIL;reg->value=reg->regaddr&255U;return 0;
}
static int ioctl(int fd,unsigned request,void *arg){
 CHECK(fd==17&&fd_open&&mutex_held&&lease_held);
 switch(request){
 case VIDIOC_ENUM_SENSOR_FMT:{struct v4l2_sensor_format_enum *e=arg;
  if(e->index>=table_count){errno=EINVAL;return -1;}e->format=table[e->index];return 0;}
 case VIDIOC_G_SENSOR_FMT:*(esp_cam_sensor_format_t*)arg=current;return 0;
 case VIDIOC_S_SENSOR_FMT:{++sets;esp_cam_sensor_format_t *s=arg;
  if(format_error){format_error=false;errno=EIO;return -1;}
  if(s->format==ESP_CAM_SENSOR_PIXFORMAT_JPEG)CHECK(usbd_camera_jpeg_capacity_get(s->width,s->height)==USBD_CAMERA_JPEG_CAPACITY);
  current=*s;return 0;}
 case VIDIOC_G_FMT:{struct v4l2_format *f=arg;CHECK(f->type==V4L2_BUF_TYPE_VIDEO_CAPTURE);
  f->fmt.pix.width=current.width;f->fmt.pix.height=current.height;f->fmt.pix.pixelformat=native_fourcc(current.format);
  f->fmt.pix.sizeimage=current.format==ESP_CAM_SENSOR_PIXFORMAT_JPEG?usbd_camera_jpeg_capacity_get(current.width,current.height):current.width*current.height*2;
  if(mismatch)f->fmt.pix.sizeimage-=128;return 0;}
 default:CHECK(false);return -1;
 }
}
static int camera_ioctl(int fd,unsigned request,void *arg,const char *name){CHECK(name);return ioctl(fd,request,arg)?ESP_FAIL:ESP_OK;}
'''
TEST = r'''
static struct mosaico_camera_t camera;
static int lock;
static void reset(void){
 vga_rate=25;
 timing_reads=timing_fail_at=0;
 memset(&camera,0,sizeof(camera));camera.video_initialized=true;camera.fd=-1;camera.lock=&lock;
 camera.config.width=640;camera.config.height=480;camera.config.pixel_format=V4L2_PIX_FMT_UYVY;
 camera.config.buffer_count=1;camera.config.frame_timeout_ms=1000;
 mutex_held=fd_open=false;lease_held=true;opens=closes=sets=capacity_sets=0;
 close_error=format_error=mismatch=id_error=false;sensor_pid=0x364c;cap_width=cap_height=0;cap_bytes=0;
 table[0]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,ESP_CAM_SENSOR_DVP,640,480,(void*)1,30};
 table[1]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_JPEG,ESP_CAM_SENSOR_DVP,2048,1536,(void*)2,15};
 table[2]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_JPEG,ESP_CAM_SENSOR_DVP,1024,768,(void*)3,25};
 table_count=3;current=table[0];
}
static void idle(void){CHECK(camera.fd==-1&&!fd_open&&!mutex_held&&lease_held&&!camera.opened&&!camera.streaming);}
int main(void){
 reset();usbd_camera_sensor_caps_t caps;
 CHECK(usbd_camera_sensor_probe(&camera,&caps)==0);idle();
 CHECK(caps.pid==0x364c&&!strcmp(caps.name,"OV3640")&&caps.count==3&&!caps.truncated);
 CHECK(caps.formats[1].width==2048&&caps.formats[1].height==1536&&caps.formats[1].pixel_format==V4L2_PIX_FMT_JPEG);
 CHECK(!sets&&!capacity_sets&&opens==1&&closes==1);
 CHECK(usbd_camera_sensor_configure(&camera,2048,1536,V4L2_PIX_FMT_JPEG,USBD_CAMERA_JPEG_CAPACITY)==0);idle();
 CHECK(camera.config.width==2048&&camera.config.height==1536&&camera.config.pixel_format==V4L2_PIX_FMT_JPEG);
 CHECK(camera.config.buffer_count==1&&camera.config.frame_timeout_ms==1000&&cap_bytes==USBD_CAMERA_JPEG_CAPACITY&&sets==1);

 reset();CHECK(usbd_camera_sensor_configure(&camera,1920,1080,V4L2_PIX_FMT_JPEG,USBD_CAMERA_JPEG_CAPACITY)==ESP_ERR_NOT_SUPPORTED);idle();
 CHECK(!sets&&!capacity_sets&&current.width==640&&camera.config.width==640);
 CHECK(usbd_camera_sensor_configure(&camera,2048,1536,V4L2_PIX_FMT_JPEG,USBD_CAMERA_JPEG_CAPACITY+128)==ESP_ERR_INVALID_ARG);
 CHECK(usbd_camera_sensor_configure(&camera,2048,1536,V4L2_PIX_FMT_JPEG,65)==ESP_ERR_INVALID_ARG);
 CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,128)==ESP_ERR_INVALID_ARG);

 reset();format_error=true;
 CHECK(usbd_camera_sensor_configure(&camera,2048,1536,V4L2_PIX_FMT_JPEG,USBD_CAMERA_JPEG_CAPACITY)==ESP_FAIL);idle();
 CHECK(camera.config.width==640&&current.width==640&&!cap_bytes&&sets==2);
 reset();mismatch=true;
 CHECK(usbd_camera_sensor_configure(&camera,2048,1536,V4L2_PIX_FMT_JPEG,USBD_CAMERA_JPEG_CAPACITY)==ESP_ERR_INVALID_SIZE);idle();
 CHECK(camera.config.width==640&&current.width==640&&!cap_bytes&&sets==2);

 reset();camera.opened=true;CHECK(usbd_camera_sensor_probe(&camera,&caps)==ESP_ERR_INVALID_STATE&&!opens);
 camera.opened=false;camera.outstanding=1;
 CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==ESP_ERR_INVALID_STATE&&!opens);
 camera.outstanding=0;camera.buffers[0]=(void*)1;
 CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==ESP_ERR_INVALID_STATE&&!opens);

 reset();close_error=true;CHECK(usbd_camera_sensor_probe(&camera,&caps)==ESP_FAIL);
 CHECK(camera.fd==17&&fd_open&&!mutex_held&&lease_held);
 CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==ESP_ERR_INVALID_STATE&&opens==1);
 close_error=false;xSemaphoreTake(camera.lock,portMAX_DELAY);CHECK(usbd_sensor_temp_close(&camera,0)==0);xSemaphoreGive(camera.lock);idle();

 reset();table[1]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_YUV422_YUYV,ESP_CAM_SENSOR_DVP,1280,720,(void*)2,15};
 table[2]=table[1];table[2].fps=25;
 CHECK(usbd_camera_sensor_probe(&camera,&caps)==0&&caps.count==2&&caps.formats[1].frame_rate==25);idle();
 CHECK(usbd_camera_sensor_configure(&camera,1280,720,V4L2_PIX_FMT_YUYV,0)==0);idle();
 CHECK(current.fps==25&&camera.config.width==1280&&camera.config.height==720&&camera.config.pixel_format==V4L2_PIX_FMT_YUYV);
 CHECK(!cap_bytes&&camera.config.buffer_count==1);

 for(unsigned reversed=0;reversed<2;reversed++){
  reset();sensor_pid=0xda4a;table[0].fps=25;
  table[1]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,ESP_CAM_SENSOR_DVP,1280,720,(void*)2,15};
  table[2]=table[1];table[2].fps=25;table[2].regs=(void*)3;
  if(reversed){esp_cam_sensor_format_t swap=table[1];table[1]=table[2];table[2]=swap;}
  CHECK(usbd_camera_sensor_probe(&camera,&caps)==0&&caps.count==2&&caps.pid==0xda4a&&caps.formats[1].frame_rate==15);idle();
  CHECK(usbd_camera_sensor_configure(&camera,1280,720,V4L2_PIX_FMT_UYVY,0)==0);idle();
  CHECK(current.width==1280&&current.height==720&&current.fps==15);
  CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==0);idle();CHECK(current.fps==25);
  CHECK(usbd_camera_sensor_configure(&camera,1280,720,V4L2_PIX_FMT_UYVY,0)==0);idle();CHECK(current.fps==15);
 }
 reset();sensor_pid=0xda4a;table[0].fps=25;table[1]=(esp_cam_sensor_format_t){ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,ESP_CAM_SENSOR_DVP,1280,720,(void*)2,25};table_count=2;
 CHECK(usbd_camera_sensor_probe(&camera,&caps)==0&&caps.count==1);idle();
 CHECK(usbd_camera_sensor_configure(&camera,1280,720,V4L2_PIX_FMT_UYVY,0)==ESP_ERR_NOT_SUPPORTED);idle();CHECK(!sets&&!capacity_sets&&current.width==640);
 reset();sensor_pid=0xda4a;table_count=1;table[0].fps=15;
 CHECK(usbd_camera_sensor_probe(&camera,&caps)==ESP_FAIL&&caps.count==0);idle();
 CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==ESP_ERR_NOT_SUPPORTED);idle();CHECK(!sets);
 for(unsigned rate=15;rate<=25;rate+=(rate==15?10:5)){
  reset();sensor_pid=0xda4a;vga_rate=rate;table_count=2;
  table[0].fps=rate;table[1]=table[0];table[1].fps=(rate==30?25:30);table[1].regs=(void*)2;
  CHECK(usbd_camera_sensor_probe(&camera,&caps)==0&&caps.count==1&&caps.formats[0].frame_rate==rate);idle();
  CHECK(usbd_camera_sensor_configure(&camera,640,480,V4L2_PIX_FMT_UYVY,0)==0);idle();CHECK(current.fps==rate);
 }
 reset();id_error=true;
 CHECK(usbd_camera_sensor_configure(&camera,1280,720,V4L2_PIX_FMT_UYVY,0)==ESP_FAIL);idle();CHECK(!sets&&!capacity_sets);
 reset();uint32_t timing[10];
 CHECK(usbd_camera_sensor_timing(&camera,timing)==ESP_ERR_INVALID_STATE&&!timing_reads);idle();
 camera.opened=camera.streaming=fd_open=true;camera.fd=17;
 CHECK(usbd_camera_sensor_timing(&camera,timing)==ESP_ERR_NOT_SUPPORTED&&!timing_reads);
 camera.sensor_id.pid=0xda4a;
 CHECK(usbd_camera_sensor_timing(&camera,timing)==0&&timing_reads==10&&timing[0]==0x0c&&timing[9]==0xf4);
 timing_reads=0;timing_fail_at=4;
 CHECK(usbd_camera_sensor_timing(&camera,timing)==ESP_FAIL&&timing_reads==4&&timing[3]==0&&timing[9]==0);
 CHECK(!mutex_held&&fd_open&&camera.fd==17&&camera.opened&&camera.streaming);
 printf("PASS sensor-native probe/config: %u checks\n",checks);return 0;
}
'''
path=OUT/'sensor-test.c'
path.write_text(STUBS+production+TEST)
exe=OUT/'sensor-test'
subprocess.run([*host_cc(),'-std=c11','-O2','-g','-Wall','-Wextra','-Werror',
                '-I'+str(include),'-I'+str(ROOT/'components/usbd_camera'),str(path),'-o',str(exe)],check=True)
result=subprocess.run([str(exe)],capture_output=True,text=True)
print(result.stdout,end='');print(result.stderr,end='')
assert result.returncode==0
(OUT/'sensor.json').write_text(json.dumps({'pass':True,'production_extension_sha256':hashlib.sha256(extension.encode()).hexdigest(),
 'scope':'Actual private extension functions and public header with V4L2/lease/FD SDK spies; no frame allocation or device call',
 'output':result.stdout.strip()},indent=2)+'\n')
