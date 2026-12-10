// SPDX-License-Identifier: MIT
// Actual generated platform function and pinned allocator flag conversion.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#define TU_ATTR_ALWAYS_INLINE
#define TU_ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define TU_CHECK_MCU(...) TEST_S31
#define OPT_MCU_ESP32S31 1
#define SOC_CPU_INTR_NUM 64
#define ESP_OK 0
#define ESP_FAIL -1
typedef int esp_err_t;
typedef int tusb_role_t;
enum {TUSB_ROLE_DEVICE=1,TUSB_ROLE_HOST=2};
typedef struct {int cpu,intno,priority;} handle_t;
typedef handle_t* intr_handle_t;
static unsigned checks,allocations,frees,priority_reads,logs;
static int alloc_error,free_error,alloc_cpu,current_cpu,intno=20;
static int last_flags,last_priority;
static bool isr,null_success;
static handle_t pool;
static struct {unsigned irqnum;} _dwc2_controller[]={{85}};
static intr_handle_t usb_ih[1];
static bool port_irq_reported[1];
#define CHECK(c) do{++checks;if(!(c)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);exit(2);}}while(0)
static bool xPortInIsrContext(void){return isr;}
static uint16_t tu_u16(unsigned hi,unsigned lo){return (hi<<8)|lo;}
static void dwc2_int_handler_wrap(void* arg){(void)arg;}
static int esp_cpu_get_core_id(void){return current_cpu;}
static int esp_intr_get_cpu(intr_handle_t h){CHECK(h!=NULL);return h->cpu;}
static int esp_intr_get_intno(intr_handle_t h){CHECK(h!=NULL);return h->intno;}
static int esp_cpu_intr_get_priority(int number){CHECK(number==intno && current_cpu==pool.cpu);++priority_reads;return pool.priority;}
static void message(const char* tag,const char* format,...){
  (void)tag;CHECK(!isr);++logs;va_list args;va_start(args,format);char s[220];vsnprintf(s,sizeof(s),format,args);va_end(args);
  if(strstr(format,"IRQ allocated"))CHECK(sscanf(strstr(s,"priority="),"priority=%d",&last_priority)==1);
}
#define ESP_LOGI(...) message(__VA_ARGS__)
#define ESP_LOGE(...) message(__VA_ARGS__)
#include "pinned_irq_flags.h"
static int esp_intr_alloc(unsigned source,int flags,void(*handler)(void*),void* arg,intr_handle_t* output){
  CHECK(source==85 && handler==dwc2_int_handler_wrap);CHECK((uintptr_t)arg==tu_u16(TUSB_ROLE_DEVICE,0)||(uintptr_t)arg==tu_u16(TUSB_ROLE_HOST,0));
  ++allocations;last_flags=flags;if(alloc_error)return alloc_error;
  pool=(handle_t){alloc_cpu,intno,esp_intr_flags_to_level(flags)};*output=null_success?NULL:&pool;return ESP_OK;
}
static int esp_intr_free(intr_handle_t h){CHECK(h==&pool);++frees;return free_error;}
#include "generated_irq_function.h"
static void reset(void){
  memset(usb_ih,0,sizeof(usb_ih));memset(port_irq_reported,0,sizeof(port_irq_reported));
  allocations=frees=priority_reads=logs=0;alloc_error=free_error=alloc_cpu=current_cpu=0;isr=null_success=false;intno=20;last_priority=-99;
}
int main(void){
  CHECK(esp_intr_flags_to_level(ESP_INTR_FLAG_LOWMED)==1);CHECK(esp_intr_flags_to_level(ESP_INTR_FLAG_LEVEL3)==3);
  reset();dwc2_int_set(0,TUSB_ROLE_DEVICE,true);
  CHECK(allocations==1 && usb_ih[0]==&pool);
  CHECK(last_flags==(TEST_S31 && TEST_EXPECT_PRIORITY==3 ? ESP_INTR_FLAG_LEVEL3:ESP_INTR_FLAG_LOWMED));
  CHECK((last_flags&(ESP_INTR_FLAG_IRAM|ESP_INTR_FLAG_SHARED|ESP_INTR_FLAG_EDGE))==0);
#if TEST_S31
  CHECK(logs==1 && priority_reads==1);CHECK(last_priority==TEST_EXPECT_PRIORITY);
  dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(allocations==1);
  isr=true;dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==0 && logs==1);isr=false;
  free_error=-8;dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==1 && usb_ih[0]==&pool);
  free_error=0;dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==2 && usb_ih[0]==NULL);
  dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==2);
  dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(allocations==2 && logs==2 && priority_reads==1);
  dwc2_int_set(0,TUSB_ROLE_DEVICE,false);
  reset();alloc_error=-4;dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(!usb_ih[0] && priority_reads==0 && logs==1);
  dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==0);
  reset();null_success=true;dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(!usb_ih[0] && priority_reads==0);
  reset();alloc_cpu=1;dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(priority_reads==0 && last_priority==-1);
  reset();intno=-1;dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(priority_reads==0 && last_priority==-1);
  reset();isr=true;dwc2_int_set(0,TUSB_ROLE_DEVICE,true);CHECK(allocations==0 && logs==0);
  reset();dwc2_int_set(3,TUSB_ROLE_DEVICE,true);CHECK(allocations==0 && logs==0);
  reset();dwc2_int_set(0,TUSB_ROLE_HOST,true);CHECK(last_flags==ESP_INTR_FLAG_LOWMED && logs==0);dwc2_int_set(0,TUSB_ROLE_HOST,false);
#else
  CHECK(logs==0 && priority_reads==0);dwc2_int_set(0,TUSB_ROLE_DEVICE,false);CHECK(frees==1);
#endif
  printf("PASS actual DWC2 IRQ allocation lifecycle S31=%d IRQ3=%d (%u assertions)\n",TEST_S31,PORT_DWC2_IRQ_LEVEL3,checks);return 0;
}
