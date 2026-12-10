// SPDX-License-Identifier: Apache-2.0
// The real DISPLAY transport, with a busy video loop and endpoint spies.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#define portENTER_CRITICAL taskENTER_CRITICAL
#define portEXIT_CRITICAL taskEXIT_CRITICAL
#ifndef USBX_DISPLAY_SOURCE
#define USBX_DISPLAY_SOURCE "../usbx_display.c"
#endif
#include USBX_DISPLAY_SOURCE
static unsigned checks, defers, wire_count, hid_count;
static bool vendor_ready=true, hid_ready=true;
static uint8_t wire[64][8], hid[64][51];
static void (*deferred)(void *);
volatile usbx_mode_t g_usbx_desc_mode=USBX_DISPLAY;
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);abort();}}while(0)
int64_t esp_timer_get_time(void) {return 1000000;}
bool tud_mounted(void) {return true;}
bool tud_suspended(void) {return false;}
bool tud_hid_n_ready(uint8_t instance) {(void)instance;return hid_ready;}
bool tud_hid_n_report(uint8_t instance,uint8_t id,const void *report,uint16_t len) {
    (void)instance;CHECK(id==USBX_RID_TOUCH && len==51 && hid_count<64);
    memcpy(hid[hid_count++],report,len);hid_ready=false;return true;
}
uint32_t tud_vendor_n_write_available(uint8_t instance) {(void)instance;return vendor_ready?64:0;}
uint32_t tud_vendor_n_write(uint8_t instance,const void *buffer,uint32_t n) {
    (void)instance;CHECK(n==8 && wire_count<64 && vendor_ready);
    memcpy(wire[wire_count++],buffer,8);vendor_ready=false;return n;
}
void usbd_defer_func(osal_task_func_t fn,void *param,bool in_isr) {
    (void)param;CHECK(!in_isr);deferred=fn;defers++;
}
#if PORT_USB_FULL_REINIT
bool usbx_defer(void (*fn)(void *),void *param) {
    usbd_defer_func(fn,param,false);
    return true;
}
#endif
typedef struct {void *items[5];unsigned count;} frame_queue_t;
QueueHandle_t xQueueCreate(unsigned n,size_t z) {CHECK(n==5 && z==sizeof(void*));return calloc(1,sizeof(frame_queue_t));}
int xQueueSend(QueueHandle_t queue,const void *p,unsigned ticks) {
    (void)ticks;frame_queue_t *q=queue;CHECK(q->count<5);memcpy(&q->items[q->count++],p,sizeof(void*));return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void *p,unsigned ticks) {
    (void)ticks;frame_queue_t *q=queue;if(!q->count)return 0;memcpy(p,&q->items[--q->count],sizeof(void*));return pdTRUE;
}
void vQueueDelete(QueueHandle_t queue) {free(queue);}
static void wake(void) {CHECK(deferred!=NULL);void(*fn)(void*)=deferred;deferred=NULL;fn(NULL);}
static void complete_vendor(void) {vendor_ready=true;tud_vendor_tx_cb(0,8);}
static void complete_hid(void) {hid_ready=true;tud_hid_report_complete_cb(0,NULL,0);}
int main(void) {
    CHECK(usbx_display_init()==ESP_OK);d.mirror=true;
    usbx_display_touch(10,20,true);
    for(int i=0;i<1000;i++)usbx_display_touch(50+i%400,100+i%300,true);
    usbx_display_touch(249,199,false);
    usbx_display_right_button(true);usbx_display_right_button(false);
    CHECK(defers==1 && "busy USB must receive one deferred touch wake");
    CHECK(d.ven_q.count==5 && d.hid_q.count==3 && "interior moves coalesce without erasing contact edges");
    // No usbx_display_poll(): video never yielded to the outer loop.
    wake();CHECK(wire_count==1 && wire[0][0]=='T' && wire[0][1] && rd16(wire[0]+2)==10);
    for(unsigned i=0;i<4;i++)complete_vendor();
    CHECK(wire_count==5 && wire[1][1] && rd16(wire[1]+2)==249 && rd16(wire[1]+4)==199);
    CHECK(!wire[2][1] && wire[3][0]=='B' && wire[3][1] && wire[4][0]=='B' && !wire[4][1]);
    complete_hid();complete_hid();
    CHECK(hid_count==3 && !hid[2][0] && rd16(hid[1]+2)==249);
    usbx_display_reset();vendor_ready=hid_ready=true;wire_count=hid_count=0;
    d.mirror=false;
    usbx_display_touch(80,90,true);wake();
    usbx_display_touch(110,120,true);wake(); // HID busy: movement remains pending.
    usbx_display_touch(110,120,false);wake();
    CHECK(!wire_count && hid_count==1);
    complete_hid();complete_hid();
    CHECK(hid_count==3 && !hid[2][0] && "HID lift also drains during continuous video");
    usbx_display_reset();d.mirror=true;vendor_ready=hid_ready=false;
    for(unsigned i=0;i<40;i++){usbx_display_touch(200,220,true);usbx_display_touch(200,220,false);}
    wake();vendor_ready=true;hid_ready=false;service_touches();
    while(d.ven_q.count)complete_vendor();
    CHECK(!wire[wire_count-1][1] && "transition overflow must cancel, never stick a button");
    usbx_display_touch(201,221,true);wake();complete_vendor();
    usbx_display_touch(201,221,false);wake();complete_vendor();
    CHECK(!wire[wire_count-1][1]);
    usbx_display_init_abort();
    printf("PASS %u DISPLAY transport checks: busy video, coalescing, contact/button order, HID and overflow\n",checks);
    return 0;
}
