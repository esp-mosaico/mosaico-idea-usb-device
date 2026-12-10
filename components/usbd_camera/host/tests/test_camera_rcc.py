#!/usr/bin/env python3
"""Run actual CAM/video lifecycle functions with the pinned RCC implementation."""
from host_compiler import host_cc
from host_sources import camera_stream_inputs, patcher
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
SDK = Path(os.environ.get('PORT_IDF_PATH', Path.home() / '.espressif/esp-idf-pinned-7b9'))
OUT = Path(os.environ.get('USBD_CAMERA_RCC_TEST_OUT', ROOT / 'build-test/factory-camera/camera-rcc')).resolve()
OUT.mkdir(parents=True, exist_ok=True)
sha = lambda data: hashlib.sha256(data).hexdigest()


def function(text, signature):
    start = text.index(signature)
    at = text.index('{', start)
    depth = 1
    for end in range(at + 1, len(text)):
        depth += (text[end] == '{') - (text[end] == '}')
        if not depth:
            return text[start:end + 1] + '\n'
    raise ValueError(signature)


def macro(text, name):
    lines = text.splitlines(keepends=True)
    start = next(i for i, line in enumerate(lines) if line.startswith('#define ' + name + '('))
    end = start
    while lines[end].rstrip().endswith('\\'):
        end += 1
    return ''.join(lines[start:end + 1])


inputs = camera_stream_inputs()
patch = patcher('patch_camera_stream_buffers')
text = patch.patch(inputs['controller'], 'controller')
comment = "    /* Drop this camera's shared LCDCAM reference. Only the last owner\n     * may reset the peripheral and disable its bus clocks. */\n"
assert text.count(comment) == 1
deinit = function(text, 'esp_err_t esp_cam_ctlr_dvp_deinit(')
assert deinit.count('PERIPH_RCC_RELEASE_ATOMIC(') == 1
old_deinit = deinit.replace(comment, '').replace('PERIPH_RCC_RELEASE_ATOMIC(', 'PERIPH_RCC_ACQUIRE_ATOMIC(')
old = text.replace(deinit, old_deinit)
# Preserve the exact historical pre-RCC controller check. Only the separately
# tested owner HALT handshake is newer than that fixture; every other byte,
# including the RCC deinit body, must still reproduce the reviewed source.
historical = old
for addition in (
    'extern unsigned IRAM_ATTR usbd_camera_capture_recovery_generation(unsigned controller);\n'
    'extern bool IRAM_ATTR usbd_camera_capture_recovery_halt(unsigned controller, unsigned generation);\n',
    '    const unsigned capture_generation = usbd_camera_capture_recovery_generation(ctlr->ctlr_id);\n',
    '        /* Publish only this ISR\'s run, after checked DMA stop and CAM stop.\n'
    '         * A concurrent controller restart invalidates the entry token. */\n'
    '        (void)usbd_camera_capture_recovery_halt(ctlr->ctlr_id, capture_generation);\n',
):
    assert historical.count(addition) == 1
    historical = historical.replace(addition, '')
assert sha(historical.encode()) == '8524fc5887ec643dc466fa0ccfdc440deba80c9e4c637e5c15620e6ae900ccbf'
(OUT / 'controller.c').write_text(text)
(OUT / 'controller-before-rcc.c').write_text(old)
for kind, source in inputs.items():
    try:
        patch.patch(source + b' ', kind)
    except ValueError:
        pass
    else:
        raise AssertionError('Unreviewed source accepted: ' + kind)

ctrl_path = SDK / 'components/esp_hw_support/periph_ctrl.c'
header_path = SDK / 'components/esp_hw_support/include/esp_private/periph_ctrl.h'
video_path = ROOT / 'managed_components/espressif__esp_video/src/esp_video_init.c'
extension_path = ROOT / 'managed_components/espressif__esp_cam_sensor/include/esp_cam_ctlr_dvp_ext.h'
ctrl, header, video = ctrl_path.read_text(), header_path.read_text(), video_path.read_text()
rcc = '\n'.join(function(ctrl, signature) for signature in (
    'void periph_rcc_enter(', 'void periph_rcc_exit(',
    'uint8_t periph_rcc_acquire_enter(', 'void periph_rcc_acquire_exit(',
    'uint8_t periph_rcc_release_enter(', 'void periph_rcc_release_exit('))
rcc += '\n' + '\n'.join(macro(header, name) for name in (
    'PERIPH_RCC_ACQUIRE_ATOMIC', 'PERIPH_RCC_RELEASE_ATOMIC', 'PERIPH_RCC_ATOMIC'))
driver = macro(text, 'DVP_CAM_CONFIG_INPUT_PIN') + '\n' + '\n'.join(function(text, signature) for signature in (
    'esp_err_t esp_cam_ctlr_dvp_init(', 'esp_err_t esp_cam_ctlr_dvp_output_clock(',
    'esp_err_t esp_cam_ctlr_dvp_deinit('))
driver += '\n' + macro(extension_path.read_text(), 'esp_cam_ctlr_dvp_init_ext')
video_type = video[video.index('typedef struct video_device_init_config {'):
                   video.index('} video_device_init_config_t;') + len('} video_device_init_config_t;')]
callbacks = '\n'.join(function(video, signature) for signature in (
    'static esp_err_t init_dvp_clk_func(', 'static esp_err_t deinit_dvp_clk_func(',
    'static esp_err_t esp_video_init_sensor_and_video_device(',
    'static esp_err_t destroy_dvp_video_device('))

STUB = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#define CONFIG_IDF_TARGET_ESP32S31 1
#define CONFIG_ESP_VIDEO_ENABLE_CAMERA_MOTOR_CONTROLLER 0
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG -2
#define ESP_ERR_INVALID_STATE -3
#define GPIO_NUM_NC -1
#define GPIO_MODE_OUTPUT 1
#define PIN_FUNC_GPIO 0
#define CAP_DVP_PERIPH_NUM 1
#define CAM_CTLR_DATA_WIDTH_8 8
#define CAM_CORE_CLK_SRC_DEFAULT 1
#define CAM_CLK_SRC_DEFAULT 2
#define ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED 0
#define I2C_CLK_SRC_DEFAULT 0
#define I2C_ADDR_BIT_LEN_7 7
#define PERIPH_MODULE_MAX 1
#define TAG "native"
#define DVP_NAME "dvp"
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_RETURN_ON_FALSE(c,e,...) do {if(!(c))return(e);}while(0)
#define ESP_RETURN_ON_ERROR(c,...) do {int err_=(c);if(err_!=ESP_OK)return err_;}while(0)
#define ESP_GOTO_ON_ERROR(c,label,...) do {ret=(c);if(ret!=ESP_OK)goto label;}while(0)
#define ESP_ERROR_CHECK(c) do {assert((c)==ESP_OK);}while(0)
static unsigned checks;
#define CHECK(c,message) do {++checks;if(!(c)){fprintf(stderr,"%s\n",message);return 1;}}while(0)
typedef int esp_err_t;
typedef int gpio_num_t;
typedef int soc_module_clk_t;
typedef int cam_clock_source_t;
typedef int shared_periph_module_t;
typedef void *i2c_master_bus_handle_t;
typedef void *esp_sccb_io_handle_t;
static uint8_t ref_counts[PERIPH_MODULE_MAX];
static int periph_spinlock,lock_depth;
static void esp_os_enter_critical_safe(int *p){(void)p;assert(lock_depth==0);lock_depth=1;}
static void esp_os_exit_critical_safe(int *p){(void)p;assert(lock_depth==1);lock_depth=0;}
static bool bus_enabled,cam_enabled;
static unsigned resets,bus_on,bus_off,core_select,source_select,clock_refs[3],pin_calls;
static int pin_failure;
static soc_module_clk_t s_dvp_clk_src[1];
static const struct {struct {int module,vsync_sig,de_sig,pclk_sig,clk_sig,data_sigs[8];} buses[1];}
 cam_periph_signals={{{0,1,2,3,4,{5,6,7,8,9,10,11,12}}}};
typedef struct {int data_width,vsync_io,de_io,pclk_io,data_io[8],xclk_io;} esp_cam_ctlr_dvp_pin_config_t;
static int esp_cam_ctlr_dvp_config_input_gpio(int pin,int sig,bool inv){
 (void)pin;(void)sig;(void)inv;++pin_calls;return pin_failure;
}
static void gpio_func_sel(int pin,int mode){(void)pin;(void)mode;}
static int gpio_set_direction(int pin,int mode){(void)pin;(void)mode;return pin_failure;}
static void esp_rom_gpio_connect_out_signal(int pin,int sig,bool a,bool b){(void)pin;(void)sig;(void)a;(void)b;}
static unsigned gpio_resets;
static int gpio_reset_pin(int pin){assert(pin==53 || pin==48);++gpio_resets;return 0;}
static int esp_clk_tree_enable_src(int source,bool on){
 assert(source==1 || source==2);
 if(on)++clock_refs[source];else{assert(clock_refs[source]);--clock_refs[source];}
 return 0;
}
static int esp_clk_tree_src_get_freq_hz(int source,int precision,uint32_t *hz){
 (void)precision;assert(source==2);*hz=160000000;return 0;
}
static void cam_ll_enable_bus_clock(int id,bool on){
 assert(id==0 && lock_depth==1);
 if(on)++bus_on;else ++bus_off;
 bus_enabled=on;
}
static void cam_ll_reset_register(int id){assert(id==0 && lock_depth==1);++resets;}
static void cam_ll_select_core_clk_src(int id,int source){assert(id==0 && source==1);++core_select;}
static unsigned usbd_camera_capture_clock_divider(void){return 1;}
static void cam_ll_set_core_clock_divider(int id,unsigned n,int a,int b){assert(!id && n==1 && !a && !b);}
static void cam_ll_enable_clk(int id,bool on){assert(id==0 && lock_depth==1);cam_enabled=on;}
static void cam_ll_select_clk_src(int id,int source){assert(id==0 && source==2);++source_select;}
static void cam_ll_set_group_clock_coeff(int id,unsigned n,int a,int b){assert(id==0 && n && !a && !b);}
typedef struct {int i2c_port,clk_source,scl_io_num,sda_io_num,glitch_ignore_cnt;
 struct {bool enable_internal_pullup;} flags;} i2c_master_bus_config_t;
typedef struct {bool init_sccb;void *i2c_handle;int freq;
 struct {int port,scl_pin,sda_pin;} i2c_config;} esp_video_init_sccb_config_t;
typedef struct {int dev_addr_length,device_address,scl_speed_hz;} sccb_i2c_config_t;
typedef struct {void *sccb_handle;int reset_pin,pwdn_pin,sensor_port;} esp_cam_sensor_config_t;
typedef struct {void *sccb_handle;} esp_cam_sensor_device_t;
typedef struct {int sccb_addr,port;esp_cam_sensor_device_t *(*detect)(const esp_cam_sensor_config_t *);} esp_cam_sensor_detect_fn_t;
typedef esp_err_t (*esp_video_create_device_fn_t)(esp_cam_sensor_device_t *,void *);
typedef esp_err_t (*esp_video_init_clk_fn_t)(void *);
typedef esp_err_t (*esp_video_deinit_clk_fn_t)(void *);
typedef struct {esp_video_init_sccb_config_t sccb_config;
 esp_cam_ctlr_dvp_pin_config_t dvp_pin;unsigned xclk_freq;} esp_video_init_dvp_config_t;
typedef struct {esp_cam_sensor_device_t *sensor;} esp_video_cam_t;
static struct {void *i2c_handle;int scl_pin,sda_pin;} s_i2c_dev[1];
enum {FAIL_NONE,FAIL_SCCB,FAIL_DETECT,FAIL_FORMAT,FAIL_CREATE,FAIL_DELETE};
static unsigned fail_stage,bus_allocs,bus_deletes,io_deletes,sensor_deletes;
static bool io_live,video_live;
static esp_cam_sensor_device_t sensor;
static int i2c_new_master_bus(const i2c_master_bus_config_t *cfg,void **out){
 assert(cfg->i2c_port==0);*out=(void*)2;++bus_allocs;return 0;
}
static int i2c_del_master_bus(void *bus){assert(bus==(void*)2);++bus_deletes;return 0;}
static int sccb_new_i2c_io(void *bus,const sccb_i2c_config_t *cfg,void **out){
 assert((bus==(void*)1 || bus==(void*)2) && cfg->device_address==0x68 && !io_live);
 if(fail_stage==FAIL_SCCB)return ESP_FAIL;
 *out=(void*)3;io_live=true;sensor.sccb_handle=*out;return 0;
}
static int esp_sccb_del_i2c_io(void *io){
 assert(io==(void*)3 && io_live);if(fail_stage==FAIL_DELETE)return ESP_FAIL;
 io_live=false;++io_deletes;return 0;
}
static esp_cam_sensor_device_t *detect_sensor(const esp_cam_sensor_config_t *cfg){
 assert(io_live && cfg->sccb_handle==(void*)3);
 return fail_stage==FAIL_DETECT?NULL:&sensor;
}
static int esp_cam_sensor_set_format(esp_cam_sensor_device_t *dev,const void *fmt){
 assert(dev==&sensor && !fmt);return fail_stage==FAIL_FORMAT?ESP_FAIL:0;
}
static int destroy_cam_device(esp_cam_sensor_device_t *dev){assert(dev==&sensor);++sensor_deletes;return 0;}
static int create_video(esp_cam_sensor_device_t *dev,void *priv){
 (void)priv;assert(dev==&sensor);if(fail_stage==FAIL_CREATE)return ESP_FAIL;video_live=true;return 0;
}
static int esp_video_device_common_get_video_cam(const char *name,esp_video_cam_t *out){
 (void)name;assert(video_live);out->sensor=&sensor;return 0;
}
static int esp_video_destroy_dvp_video_device(void){assert(video_live);video_live=false;return 0;}
'''

TEST = r'''
static esp_cam_ctlr_dvp_pin_config_t pins(void){
 esp_cam_ctlr_dvp_pin_config_t p={.data_width=8,.vsync_io=-1,.de_io=-1,.pclk_io=-1,.xclk_io=-1};
 for(unsigned i=0;i<8;i++)p.data_io[i]=-1;return p;
}
static void reset(void){
 assert(!lock_depth);memset(ref_counts,0,sizeof(ref_counts));memset(clock_refs,0,sizeof(clock_refs));
 memset(s_dvp_clk_src,0,sizeof(s_dvp_clk_src));memset(s_i2c_dev,0,sizeof(s_i2c_dev));
 bus_enabled=cam_enabled=io_live=video_live=false;
 resets=bus_on=bus_off=core_select=source_select=pin_calls=gpio_resets=0;
 bus_allocs=bus_deletes=io_deletes=sensor_deletes=0;pin_failure=0;fail_stage=FAIL_NONE;
}
static bool balanced(void){return !ref_counts[0] && !clock_refs[1] && !clock_refs[2] && !cam_enabled && !bus_enabled;}
int main(void){
 esp_cam_ctlr_dvp_pin_config_t p=pins();
 reset();CHECK(esp_cam_ctlr_dvp_init(0,2,&p)==0,"normal init failed");
 CHECK(ref_counts[0]==1 && clock_refs[1]==1 && clock_refs[2]==1,"normal init ownership missing");
 CHECK(esp_cam_ctlr_dvp_deinit(0)==0,"normal deinit failed");
 CHECK(balanced(),"normal init/deinit reference must balance");
 CHECK(resets==2 && bus_on==1 && bus_off==1 && core_select==1,"last owner reset/gates missing");
 for(unsigned i=0;i<1024;i++){
  CHECK(esp_cam_ctlr_dvp_init(0,2,&p)==0,"reopen failed");
  CHECK(esp_cam_ctlr_dvp_deinit(0)==0 && balanced(),"repeated lifecycle leaked or wrapped RCC");
 }
 CHECK(resets==2050 && bus_on==1025 && bus_off==1025,"repeated lifecycle did not reset every generation");

 reset();PERIPH_RCC_ACQUIRE_ATOMIC(0,ref){assert(ref==0);cam_ll_enable_bus_clock(0,true);}
 CHECK(esp_cam_ctlr_dvp_init(0,2,&p)==0,"shared owner camera init failed");
 CHECK(ref_counts[0]==2 && !resets && !core_select,"shared LCDCAM owner was reset on init");
 CHECK(esp_cam_ctlr_dvp_deinit(0)==0,"shared owner deinit failed");
 CHECK(ref_counts[0]==1 && bus_enabled && !bus_off && !resets,"shared LCDCAM owner must survive camera release");
 CHECK(!clock_refs[1] && !clock_refs[2] && !cam_enabled,"camera clocks not released with shared owner");
 PERIPH_RCC_RELEASE_ATOMIC(0,ref){assert(ref==0);cam_ll_enable_bus_clock(0,false);}
 CHECK(balanced(),"external owner cleanup failed");

 reset();CHECK(esp_cam_ctlr_dvp_init(1,2,&p)==ESP_ERR_INVALID_ARG && balanced(),"invalid init changed references");
 CHECK(esp_cam_ctlr_dvp_deinit(1)==ESP_ERR_INVALID_ARG && balanced(),"invalid deinit changed references");
 p.vsync_io=55;pin_failure=ESP_FAIL;
 CHECK(esp_cam_ctlr_dvp_init(0,2,&p)==ESP_FAIL && balanced(),"GPIO init failure must not acquire RCC");
 CHECK(pin_calls==1 && !resets,"GPIO failure reached peripheral reset");

 esp_video_init_dvp_config_t dvp={.dvp_pin=pins(),.xclk_freq=24000000};
 reset();dvp.dvp_pin.xclk_io=17;
 CHECK(init_dvp_clk_func(&dvp)==ESP_ERR_INVALID_ARG,"noninteger XCLK failure not propagated");
 CHECK(balanced() && resets==2 && bus_off==1,"failed clock init must release acquired RCC");

 static const esp_cam_sensor_detect_fn_t detector={.sccb_addr=0x68,.port=0,.detect=detect_sensor};
 for(unsigned owned=0;owned<2;owned++)for(unsigned stage=FAIL_SCCB;stage<=FAIL_CREATE;stage++){
  reset();dvp.dvp_pin=pins();dvp.xclk_freq=0;
  esp_video_init_sccb_config_t sccb={.init_sccb=owned,.i2c_handle=(void*)1,.freq=400000};
  sccb.i2c_config.port=0;sccb.i2c_config.sda_pin=0;sccb.i2c_config.scl_pin=1;
  uint8_t inited=0;video_device_init_config_t cfg={.sccb_config=&sccb,.create_func=create_video,
   .init_clk_func=init_dvp_clk_func,.deinit_clk_func=deinit_dvp_clk_func,.clk_priv=&dvp,.device_inited=&inited};
  cfg.sensor_cfg.detect=(esp_cam_sensor_detect_fn_t*)&detector;cfg.sensor_cfg.reset_pin=53;cfg.sensor_cfg.pwdn_pin=48;
  fail_stage=stage;int ret=esp_video_init_sensor_and_video_device(&cfg);
  CHECK(ret==(stage==FAIL_DETECT?ESP_OK:ESP_FAIL),"actual video failure status changed");
  CHECK(balanced(),"failed sensor/video init must release acquired RCC");
  CHECK(!inited && !io_live && !video_live,"failed init published or retained device");
  CHECK(bus_allocs==owned && bus_deletes==owned,"borrowed I2C bus must not be deleted");
  CHECK(stage==FAIL_SCCB?!resets:resets==2,"failure cleanup reset count wrong");
 }
 reset();dvp.dvp_pin=pins();dvp.xclk_freq=0;
 esp_video_init_sccb_config_t sccb={.i2c_handle=(void*)1,.freq=400000};
 uint8_t inited=0;video_device_init_config_t cfg={.sccb_config=&sccb,.create_func=create_video,
  .init_clk_func=init_dvp_clk_func,.deinit_clk_func=deinit_dvp_clk_func,.clk_priv=&dvp,.device_inited=&inited};
 cfg.sensor_cfg.detect=(esp_cam_sensor_detect_fn_t*)&detector;cfg.sensor_cfg.reset_pin=53;cfg.sensor_cfg.pwdn_pin=48;
 CHECK(esp_video_init_sensor_and_video_device(&cfg)==0 && inited && ref_counts[0]==1,"successful video init must retain one RCC owner");
 fail_stage=FAIL_DELETE;CHECK(destroy_dvp_video_device()==ESP_FAIL && ref_counts[0]==1,"failed close must retain owned hardware");
 fail_stage=FAIL_NONE;CHECK(destroy_dvp_video_device()==0 && balanced(),"successful video close must release RCC");
 CHECK(!video_live && !io_live && !bus_deletes,"normal close damaged borrowed I2C ownership");
 printf("PASS %u actual lifecycle checks:1025cycles,sharedowner,preacquire/XCLK/SCCB/sensor/format/create/close failures\n",checks);
 return 0;
}
'''

production = rcc + '\n' + driver + '\n' + video_type + '\n' + callbacks
cc = host_cc()
flags = [*cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-Wno-unused-parameter', '-fsanitize=address,undefined']


def compile_run(name, body):
    source = OUT / (name + '.c')
    source.write_text(STUB + body + TEST)
    command = [*flags, str(source), '-o', str(OUT / name)]
    compiled = subprocess.run(command, capture_output=True, text=True)
    (OUT / (name + '-compile.log')).write_text(compiled.stdout + compiled.stderr)
    if compiled.returncode:
        raise RuntimeError(compiled.stderr)
    run = subprocess.run([str(OUT / name)], capture_output=True, text=True)
    (OUT / (name + '.log')).write_text(run.stdout + run.stderr)
    return run, command


run, command = compile_run('rcc', production)
assert run.returncode == 0, run.stderr
print(run.stdout, end='')
negatives = {}
for name, before, after, expected in (
    ('old-acquire', deinit, old_deinit, 'normal init/deinit reference must balance'),
    ('reset-shared-owner', deinit, deinit.replace('if (ref_count == 0)', 'if (1)'),
     'shared LCDCAM owner must survive camera release'),
    ('skip-failed-sensor-cleanup', '        config->deinit_clk_func(config->clk_priv);',
     '        (void)config->clk_priv;', 'failed sensor/video init must release acquired RCC'),
    ('skip-failed-clock-cleanup', 'fail_0:\n    esp_cam_ctlr_dvp_deinit(dvp_ctlr_id);',
     'fail_0:\n    (void)dvp_ctlr_id;', 'failed clock init must release acquired RCC'),
):
    assert production.count(before) == 1, name
    negative, _ = compile_run(name, production.replace(before, after))
    assert negative.returncode != 0 and expected in negative.stderr, (name, negative.stderr)
    negatives[name] = dict(exit_code=negative.returncode, expected_failure=expected)
print('PASS4 negative controls:oldACQUIRE,shared-owner reset,failedsensor cleanup,failedclock cleanup')

# Exercise the actual CMake generator without compiling IDF/firmware objects.
cmake = shutil.which('cmake')
assert cmake, 'A local CMake is required for the private generation contract'
fixture, build = OUT / 'cmake-source', OUT / 'cmake-build'
fixture.mkdir(exist_ok=True)
for rel, data in (('factory_camera/esp_cam_ctlr_dvp_gdma.c', inputs['dma']),
                  ('usbd_camera/esp_cam_ctlr_dvp_cam.c', inputs['controller'])):
    p = build / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_bytes(data)
video_dir = fixture / 'video'
(video_dir / 'src').mkdir(parents=True, exist_ok=True)
(video_dir / 'src/esp_video_buffer.c').write_bytes(inputs['buffer'])
cmake_body = f'''cmake_minimum_required(VERSION 3.20)
project(camera_rcc_generation C)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_library(cam STATIC "${{CMAKE_BINARY_DIR}}/factory_camera/esp_cam_ctlr_dvp_gdma.c" "${{CMAKE_BINARY_DIR}}/usbd_camera/esp_cam_ctlr_dvp_cam.c")
add_library(video STATIC "{video_dir}/src/esp_video_buffer.c")
function(idf_build_get_property var property)
 set(${{var}} "{sys.executable}" PARENT_SCOPE)
endfunction()
function(idf_component_get_property var component property)
 if(property STREQUAL "COMPONENT_LIB")
  if(component STREQUAL "esp_driver_cam")
   set(${{var}} cam PARENT_SCOPE)
  else()
   set(${{var}} video PARENT_SCOPE)
  endif()
 else()
  set(${{var}} "{video_dir}" PARENT_SCOPE)
 endif()
endfunction()
include("{ROOT}/tools/cmake/camera_stream_buffers.cmake")
get_target_property(cam_sources cam SOURCES)
file(WRITE "${{CMAKE_BINARY_DIR}}/resolved-camera-sources.txt" "${{cam_sources}}")
get_property(dependencies DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS)
file(WRITE "${{CMAKE_BINARY_DIR}}/configure-dependencies.txt" "${{dependencies}}")
'''
(fixture / 'CMakeLists.txt').write_text(cmake_body)
configured = subprocess.run([cmake, '-S', str(fixture), '-B', str(build)], capture_output=True, text=True)
(OUT / 'cmake-configure.log').write_text(configured.stdout + configured.stderr)
assert configured.returncode == 0, configured.stdout + configured.stderr
generated = build / 'usbd_camera_stream/esp_cam_ctlr_dvp_cam.c'
assert generated.read_text() == text
resolved = (build / 'resolved-camera-sources.txt').read_text().split(';')
assert str(generated) in resolved and str(build / 'usbd_camera/esp_cam_ctlr_dvp_cam.c') not in resolved
deps = [str(Path(value).resolve()) for value in
        (build / 'configure-dependencies.txt').read_text().split(';')]
assert str(ROOT / 'tools/patch_camera_stream_buffers.py') in deps
assert str(build / 'usbd_camera/esp_cam_ctlr_dvp_cam.c') in deps
assert str(build / 'factory_camera/esp_cam_ctlr_dvp_gdma.c') in deps
assert str(video_dir / 'src/esp_video_buffer.c') in deps
print('PASS actual CMake private source replacement and tool/input configure dependencies;no firmware compilation')

dump = dict(passed=True, hardware_IO=False, firmware_build=False, asan_ubsan=True,
    baseline_generated_SHA256=sha(old.encode()), fixed_generated_SHA256=sha(text.encode()),
    patch_SHA256=sha((ROOT / 'tools/patch_camera_stream_buffers.py').read_bytes()),
    actual_RCC_implementation=dict(path=str(ctrl_path), SHA256=sha(ctrl.encode())),
    actual_RCC_macros=dict(path=str(header_path), SHA256=sha(header.encode())),
    actual_video_implementation=dict(path=str(video_path), SHA256=sha(video.encode())),
    actual_native_functions_SHA256=sha(production.encode()), compiler_command=command,
    positive=run.stdout.strip(), negative_controls=negatives,
    cmake=dict(generated=str(generated), generated_matches_native=True,
               target_sources=resolved, configure_dependencies=deps))
(OUT / 'verification.json').write_text(json.dumps(dump, indent=2) + '\n')

# GPIO34 is the camera flash gate. Run the same camera claim/release and IDF
# reservation/config/reset functions that produce the runtime conflict warning.
bsp_path = ROOT / '../../src/esp-mosaico-vibe/submodule/esp-mosaico-bsp/components/mosaico_module_camera/mosaico_camera.c'
bsp = patcher('patch_camera_native').patch_bsp(bsp_path.read_bytes(), '')
gpio = (SDK / 'components/esp_driver_gpio/src/gpio.c').read_text()
reserve = (SDK / 'components/esp_hw_support/esp_gpio_reserve.c').read_text()
flash_production = '\n'.join(function(reserve, signature) for signature in (
    'uint64_t esp_gpio_reserve(', 'uint64_t esp_gpio_revoke(', 'bool esp_gpio_is_reserved('))
flash_production += '\n' + '\n'.join(function(gpio, signature) for signature in (
    'esp_err_t gpio_config(', 'esp_err_t gpio_reset_pin('))
flash_production += '\n' + '\n'.join(function(bsp, signature) for signature in (
    'static esp_err_t camera_flash_force_off(', 'static esp_err_t camera_hardware_acquire(',
    'static esp_err_t camera_hardware_release('))
flash_stub = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <inttypes.h>
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG -2
#define ESP_ERR_INVALID_STATE -3
#define ESP_ERR_NOT_SUPPORTED -4
#define ESP_RETURN_ON_FALSE(c,e,...) do {if(!(c))return(e);}while(0)
#define ESP_RETURN_ON_ERROR(c,...) do {int e_=(c);if(e_)return e_;}while(0)
#define GPIO_CHECK(c,s,e) ESP_RETURN_ON_FALSE(c,e)
#define BIT(n) (1U<<(n))
#define BIT64(n) (UINT64_C(1)<<(n))
#define SOC_GPIO_VALID_GPIO_MASK UINT64_MAX
#define SOC_GPIO_VALID_OUTPUT_GPIO_MASK UINT64_MAX
#define GPIO_PIN_COUNT 64
#define GPIO_IS_VALID_GPIO(n) ((n)==34)
#define GPIO_IS_VALID_OUTPUT_GPIO(n) GPIO_IS_VALID_GPIO(n)
#define SOC_RTCIO_PIN_COUNT 0
#define SOC_GPIO_SUPPORT_PIN_HYS_FILTER 0
#define SOC_GPIO_SUPPORT_PIN_HYS_CTRL_BY_EFUSE 0
#define GPIO_MODE_DEF_INPUT 1
#define GPIO_MODE_DEF_OUTPUT 2
#define GPIO_MODE_DEF_OD 4
#define GPIO_MODE_OUTPUT_OD 6
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
#define PIN_FUNC_GPIO 0
#define GPIO_NUM_NC -1
enum {GPIO_NUM_4=4,GPIO_NUM_12=12,GPIO_NUM_13=13,GPIO_NUM_15=15,GPIO_NUM_16=16,
 GPIO_NUM_17=17,GPIO_NUM_18=18,GPIO_NUM_19=19,GPIO_NUM_33=33,GPIO_NUM_34=34,
 GPIO_NUM_48=48,GPIO_NUM_53=53,GPIO_NUM_55=55};
#define BSP_SUBBOARD_SLOT_LEFT 0
#define CAMERA_XCLK_STABILIZATION_MS 20
#define CAMERA_SCCB_FREQ_HZ 100000
#define USB_SERIAL_JTAG_LL_INTR_MASK 255
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
typedef int esp_err_t;
typedef int gpio_num_t;
typedef int bsp_subboard_slot_t;
typedef struct {uint64_t pin_bit_mask;int mode,pull_up_en,pull_down_en,intr_type;} gpio_config_t;
typedef struct {int address_select_gpio;} bsp_subboard_slot_config_t;
typedef struct {int data_io[8],vsync_io,de_io,pclk_io,xclk_io,reset_io,pwdn_io,flash_io;
 unsigned xclk_freq_hz,xclk_stabilization_ms,sccb_freq_hz;} mosaico_camera_hw_config_t;
static const char *TAG="camera",*GPIO_TAG="gpio";
static _Atomic uint64_t s_reserved_pin_mask;
static int s_hardware_lock;
static bool s_hardware_claimed,s_usj_pad_was_enabled,s_usj_clock_was_enabled;
static uint32_t s_usj_intr_enable_mask;
static struct {void *gpio_hal;} gpio_context;
static bool input,output,od,pullup,pulldown,pad=true,clock_on=true;
static unsigned gpio_warnings,level_calls,intr_mask=23;
static int flash_level=1,fail_level,fail_sleep;
static void log_noop(const char *tag,const char *fmt,...){(void)tag;(void)fmt;}
#define ESP_LOGD(...) log_noop(__VA_ARGS__)
#define ESP_LOGI(...) log_noop(__VA_ARGS__)
#define ESP_LOGE(...) log_noop(__VA_ARGS__)
#define ESP_LOGW(...) (++gpio_warnings)
static bool gpio_hal_input_is_enabled(void *h,int n){(void)h;assert(n==34);return input;}
static void gpio_hal_func_sel(void *h,int n,int f){(void)h;assert(n==34 && !f);}
#define GPIO_STATE_FN(name,state,value) static int name(int n){assert(n==34);state=value;return 0;}
GPIO_STATE_FN(gpio_input_enable,input,true)
GPIO_STATE_FN(gpio_input_disable,input,false)
GPIO_STATE_FN(gpio_output_enable,output,true)
GPIO_STATE_FN(gpio_output_disable,output,false)
GPIO_STATE_FN(gpio_od_enable,od,true)
GPIO_STATE_FN(gpio_od_disable,od,false)
GPIO_STATE_FN(gpio_pullup_en,pullup,true)
GPIO_STATE_FN(gpio_pullup_dis,pullup,false)
GPIO_STATE_FN(gpio_pulldown_en,pulldown,true)
GPIO_STATE_FN(gpio_pulldown_dis,pulldown,false)
static int gpio_intr_enable(int n){assert(n==34);return 0;}
static int gpio_intr_disable(int n){assert(n==34);return 0;}
static int gpio_set_intr_type(int n,int t){assert(n==34 && !t);return 0;}
static int gpio_set_level(int n,int level){assert(n==34);++level_calls;
 if(fail_level){fail_level=0;return ESP_FAIL;}flash_level=level;return 0;}
static int gpio_sleep_sel_dis(int n){assert(n==34);return fail_sleep?ESP_FAIL:0;}
static int bsp_subboard_init(void){return 0;}
static int bsp_subboard_get_slot_config(int slot,bsp_subboard_slot_config_t *p){
 assert(slot==0);p->address_select_gpio=5;return 0;}
static int bsp_subboard_map_gpio(int slot,int pin){assert(slot==0);return pin;}
static bool usb_serial_jtag_ll_phy_is_pad_enabled(void){return pad;}
static bool usb_serial_jtag_ll_module_is_enabled(void){return clock_on;}
static unsigned usb_serial_jtag_ll_get_intr_ena_status(void){return intr_mask;}
static void usb_serial_jtag_ll_disable_intr_mask(unsigned mask){intr_mask&=~mask;}
static void usb_serial_jtag_ll_ena_intr_mask(unsigned mask){intr_mask|=mask;}
static void usb_serial_jtag_ll_phy_enable_pad(bool on){pad=on;}
static void usb_serial_jtag_ll_enable_bus_clock(bool on){clock_on=on;}
'''
flash_test = r'''
int main(void){
 mosaico_camera_hw_config_t hw;
 assert(camera_hardware_acquire(1,&hw)==ESP_ERR_NOT_SUPPORTED && !level_calls);
 assert(camera_hardware_acquire(0,NULL)==ESP_ERR_INVALID_ARG && !level_calls);
 for(unsigned cycle=0;cycle<256;cycle++){
  assert(camera_hardware_acquire(0,&hw)==0 && hw.flash_io==34);
  assert(esp_gpio_is_reserved(BIT64(34)) && output && od && flash_level==1);
  assert(!pad && !clock_on && !intr_mask);
  assert(gpio_set_level(34,0)==0);unsigned calls=level_calls;
  assert(camera_hardware_acquire(0,&hw)==ESP_ERR_INVALID_STATE);
  assert(level_calls==calls && flash_level==0 && !gpio_warnings);
  assert(camera_hardware_release(0)==0 && !s_hardware_claimed);
  assert(!esp_gpio_is_reserved(BIT64(34)) && "flash GPIO reservation not released");
  assert(!output && pullup && !pulldown && flash_level==1);
  assert(pad && clock_on && intr_mask==23);
 }
 assert(!gpio_warnings);
 assert(camera_hardware_acquire(0,&hw)==0);fail_level=1;
 assert(camera_hardware_release(0)==ESP_FAIL && s_hardware_claimed);
 assert(esp_gpio_is_reserved(BIT64(34)) && !pad && !clock_on);
 assert(camera_hardware_release(0)==0 && !esp_gpio_is_reserved(BIT64(34)));
 unsigned calls=level_calls;
 assert(camera_hardware_release(0)==0 && level_calls==calls);
 fail_sleep=1;assert(camera_hardware_acquire(0,&hw)==ESP_FAIL);
 assert(!s_hardware_claimed && !esp_gpio_is_reserved(BIT64(34)) && !output);
 assert(pad && clock_on && intr_mask==23);fail_sleep=0;
 fail_level=1;assert(camera_hardware_acquire(0,&hw)==ESP_FAIL && !s_hardware_claimed);
 assert(camera_hardware_acquire(0,&hw)==0 && !gpio_warnings);
 assert(camera_hardware_release(0)==0 && !esp_gpio_is_reserved(BIT64(34)));
 puts("PASS actual flash GPIO lifecycle:256 reopen cycles, duplicate claim, failed init/release, safe gate and GPIO reservation");
}
'''


def run_flash(name, body):
    source = OUT / (name + '.c')
    source.write_text(flash_stub + body + flash_test)
    subprocess.run([*flags, str(source), '-o', str(OUT / name)], check=True)
    return subprocess.run([str(OUT / name)], capture_output=True, text=True)


flash = run_flash('flash-gpio', flash_production)
assert flash.returncode == 0, flash.stderr
print(flash.stdout, end='')
release_line = '    ESP_RETURN_ON_ERROR(gpio_reset_pin(GPIO_NUM_34), TAG, "release camera flash GPIO failed");'
assert flash_production.count(release_line) == 1
negative = run_flash('flash-gpio-unreleased', flash_production.replace(release_line, ''))
assert negative.returncode != 0 and 'flash GPIO reservation not released' in negative.stderr
print('PASS negative control:unreleased flash GPIO rejected')
