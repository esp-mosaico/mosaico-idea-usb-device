// SPDX-License-Identifier: MIT
// Actual patched DCD functions, with explicit emulated MMIO/USB event timing.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tusb.h"
#include "device/dcd.h"
#include "dwc2_type.h"
#include "usbx_dwc2_iso.h"

static unsigned checks, locks, events, successes, failures, writes;
static unsigned write_limit=UINT16_MAX;
static bool dma, auto_queue;
static uint8_t requeue_ep, fifo_pattern;
static uint32_t clock_frame;
static uint8_t packets[4][256];
static dwc2_regs_t regs;
static const dwc2_controller_t _dwc2_controller[] = {{.ep_count=4}};
static struct {uint8_t setup_buffer[24];} _dcd_usbbuf;
#define DWC2_REG(port) (&regs)
#define CHECK(c) do {++checks;if(!(c)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);exit(2);}}while(0)
#define DWC2_EP_MAX 4
#define DWC2_DEBUG 2
static void usbd_spin_lock(bool in_isr) {(void)in_isr;CHECK(locks==0);++locks;}
static void usbd_spin_unlock(bool in_isr) {(void)in_isr;CHECK(locks==1);--locks;}
static bool dma_device_enabled(const dwc2_regs_t* p) {(void)p;return dma;}
static uint8_t dwc2_ep_count(const dwc2_regs_t* p) {(void)p;return 4;}
static bool edpt_is_enabled(dwc2_dep_t* dep) {return (dep->ctl&EPCTL_EPENA)!=0;}
static uint16_t epin_write_tx_fifo(dwc2_regs_t* dwc2,uint8_t epnum);
static void edpt_disable(uint8_t port,uint8_t ep,bool stall);
static void dfifo_flush_tx(dwc2_regs_t* p,uint8_t n) {(void)p;(void)n;}
static void dfifo_flush_rx(dwc2_regs_t* p) {(void)p;}
static void dfifo_device_init(uint8_t p) {(void)p;}
static bool pti_device_enabled(const dwc2_regs_t* p) {(void)p;return false;}
static void pti_configure(dwc2_regs_t* p) {(void)p;}
static void dma_setup_prepare(uint8_t p) {(void)p;}
static void tu_hwfifo_read(const volatile uint32_t* fifo,void* dst,uint16_t n,void* ctx) {
  (void)fifo;(void)ctx;memset(dst,fifo_pattern,n);
}
#include "generated_dwc2_functions.h"

static uint16_t epin_write_tx_fifo(dwc2_regs_t* dwc2,uint8_t epnum) {
  (void)dwc2;++writes;xfer_ctl_t* x=XFER_CTL_BASE(epnum,TUSB_DIR_IN);
  unsigned n=tu_min16(x->total_len,write_limit);
  if(x->ff)tu_fifo_advance_read_pointer(x->ff,tu_min16(n,tu_fifo_count(x->ff)));
  else x->buffer+=n;
  return n;
}
static void edpt_disable(uint8_t port,uint8_t ep,bool stall) {
  (void)stall;port_iso_cancel(port,tu_edpt_number(ep),tu_edpt_dir(ep));
  regs.ep[tu_edpt_dir(ep)==TUSB_DIR_IN ? 0:1][tu_edpt_number(ep)].ctl&=~EPCTL_EPENA;
}
static void set_now(uint32_t frame) {
  clock_frame=frame;dwc2_dsts_t dsts={.value=regs.dsts};dsts.frame_number=frame&PORT_ISO_FRAME_MASK;regs.dsts=dsts.value;
}
static void normalize(void) {
  for(unsigned d=0;d<2;d++)for(unsigned n=1;n<4;n++) {
    dwc2_dep_t* p=&regs.ep[d][n];uint32_t v=p->ctl;
    if(v&EPCTL_SD0PID_SEVNFRM)v&=~(1u<<16);
    if(v&EPCTL_SODDFRM)v|=1u<<16;
    p->ctl=v&~(EPCTL_SD0PID_SEVNFRM|EPCTL_SODDFRM);
  }
}
static void hardware_ack(void) {
  if((regs.dctl&DCTL_CGONAK)!=0){regs.gintsts&=~GINTSTS_BOUTNAKEFF;regs.dctl&=~DCTL_CGONAK;}
  if((regs.dctl&DCTL_SGONAK)!=0){CHECK((regs.gintsts&GINTSTS_BOUTNAKEFF)==0);regs.gintsts|=GINTSTS_BOUTNAKEFF;regs.dctl&=~DCTL_SGONAK;}
  for(unsigned d=0;d<2;d++)for(unsigned n=1;n<4;n++) {
    dwc2_dep_t* p=&regs.ep[d][n];
    if(d==0 && (p->ctl&EPCTL_SNAK)!=0){p->intr|=DIEPINT_INEPNE;p->ctl&=~EPCTL_SNAK;}
    if((p->ctl&EPCTL_EPDIS)!=0){p->ctl&=~(EPCTL_EPDIS|EPCTL_EPENA);p->intr|=DIEPINT_EPDISD;}
  }
  regs.grstctl&=~GRSTCTL_TXFFLSH;regs.grstctl|=GRSTCTL_AHBIDL;
}
void dcd_event_handler(dcd_event_t const* event,bool in_isr) {
  (void)in_isr;CHECK(locks==0);
  if(event->event_id!=DCD_EVENT_XFER_COMPLETE)return;
  ++events;unsigned ep=event->xfer_complete.ep_addr;
  if(event->xfer_complete.result==XFER_RESULT_SUCCESS)++successes;else ++failures;
  CHECK(XFER_CTL_BASE(tu_edpt_number(ep),tu_edpt_dir(ep))->port_iso.state==PORT_ISO_IDLE);
  if(auto_queue && ep==requeue_ep) {
    memset(packets[tu_edpt_number(ep)],events&255,sizeof(packets[0]));
    CHECK(dcd_edpt_xfer(0,ep,packets[tu_edpt_number(ep)],tu_edpt_dir(ep)?192:196,true));
  }
}
static tusb_desc_endpoint_t endpoint(unsigned ep,unsigned interval,unsigned type,unsigned usage) {
  tusb_desc_endpoint_t d={.bLength=7,.bDescriptorType=TUSB_DESC_ENDPOINT,
    .bEndpointAddress=ep,.wMaxPacketSize=196,.bInterval=interval};
  d.bmAttributes.xfer=type;d.bmAttributes.usage=usage;
  if(type==TUSB_XFER_ISOCHRONOUS && usage==0)d.bmAttributes.sync=TUSB_ISO_EP_ATT_ASYNCHRONOUS >> 2;
  return d;
}
static void reset(unsigned speed) {
  memset(&regs,0,sizeof(regs));memset(xfer_status,0,sizeof(xfer_status));memset(&_dcd_data,0,sizeof(_dcd_data));
  dwc2_dsts_t dsts={.value=0};dsts.enum_speed=speed;regs.dsts=dsts.value;
  regs.gsnpsid=DWC2_CORE_REV_4_20a;dma=false;auto_queue=false;events=successes=failures=writes=0;locks=0;
  regs.grstctl=GRSTCTL_AHBIDL;
  write_limit=UINT16_MAX;
  set_now(0);
}
static void activate(unsigned ep,unsigned interval) {
  tusb_desc_endpoint_t d=endpoint(ep,interval,TUSB_XFER_ISOCHRONOUS,0);edpt_activate(0,&d);regs.ep[tu_edpt_dir(ep)?0:1][tu_edpt_number(ep)].intr=0;normalize();
}
static void rx_word(unsigned status,unsigned frame,unsigned bytes) {
  dwc2_grxstsp_t w={.value=0};w.ep_ch_num=1;w.packet_status=status;w.frame_number=frame&15;w.byte_count=bytes;
  regs.grxstsp=w.value;regs.epout[1].tsiz=4;handle_rxflvl_irq(0);regs.epout[1].intr=0;
}
static void complete_packet(unsigned ep,unsigned frame,unsigned delay,bool wrong_fn) {
  set_now(frame+delay);
  if(tu_edpt_dir(ep)==TUSB_DIR_OUT) {
    regs.epout[1].ctl&=~EPCTL_EPENA;
#ifdef NEG_WATCHDOG_FIRST
    port_iso_poll(0);CHECK(XFER_CTL_BASE(1,0)->port_iso.state==PORT_ISO_ARMED);
#endif
    unsigned fn=wrong_fn ? (frame>>3):frame;
    rx_word(GRXSTS_PKTSTS_RX_DATA,fn,192);
    CHECK(XFER_CTL_BASE(1,0)->port_iso.rx_phase_valid);
    regs.gintsts&=~GINTSTS_RXFLVL;
    rx_word(GRXSTS_PKTSTS_RX_COMPLETE,fn,0);
  } else {
    regs.epin[1].ctl&=~EPCTL_EPENA;
    dwc2_diepint_t intr={.value=0};intr.xfer_complete=1;handle_epin_slave(0,1,intr);
  }
  normalize();
  port_iso_poll(0);normalize();
}
static void stream(unsigned ep,unsigned phase,unsigned start,unsigned delay) {
  reset(DCFG_SPEED_HIGH);set_now(start);activate(ep,4);
  requeue_ep=ep;auto_queue=true;CHECK(dcd_edpt_xfer(0,ep,packets[1],tu_edpt_dir(ep)?192:196,false));normalize();
  unsigned first=0,stop=start+2600;
  for(unsigned f=start;f<stop && successes<40;f++) {
    set_now(f);hardware_ack();
    port_iso_xfer_t* p=&XFER_CTL_BASE(1,tu_edpt_dir(ep))->port_iso;
    dwc2_dep_t* dep=&regs.ep[tu_edpt_dir(ep)?0:1][1];
    // The controller's incomplete service is inactive even if EPENA remains 1.
    // A request can receive only in the one target service for which it armed.
    if((f&7)==phase && p->state==PORT_ISO_ARMED && p->target==(f&PORT_ISO_FRAME_MASK) &&
       ((dep->ctl>>16)&1)==(f&1)) {
#ifdef NEG_WRONG_FN_UNITS
      complete_packet(ep,f,delay,true);
#else
      complete_packet(ep,f,delay,false);
#endif
      if(!first)first=f-start+1;
      f+=delay;
    } else {
      port_iso_poll(0);normalize();
    }
  }
  CHECK(first>0 && first<400);CHECK(successes==40);
  CHECK(XFER_CTL_BASE(1,tu_edpt_dir(ep))->port_iso.phase_known);
  CHECK(XFER_CTL_BASE(1,tu_edpt_dir(ep))->port_iso.phase==phase);
}
static void scope(void) {
  for(unsigned speed=0;speed<2;speed++)for(unsigned type=1;type<=3;type++)for(unsigned i=0;i<=5;i++)for(unsigned usage=0;usage<=1;usage++) {
    reset(speed?DCFG_SPEED_FULL_30_60MHZ:DCFG_SPEED_HIGH);
    tusb_desc_endpoint_t d=endpoint(1,i,type,usage);edpt_activate(0,&d);
    CHECK(XFER_CTL_BASE(1,0)->port_iso.eligible==(!speed&&type==1&&!usage&&i>=2&&i<=4));
  }
  reset(DCFG_SPEED_HIGH);dma=true;activate(1,4);CHECK(!XFER_CTL_BASE(1,0)->port_iso.eligible);
  reset(DCFG_SPEED_HIGH);activate(1,1);set_now(23);CHECK(dcd_edpt_xfer(0,1,packets[1],24,false));normalize();
  CHECK(((regs.epout[1].ctl>>16)&1)==0);CHECK(_dcd_data.port_iso_work==0);
  reset(DCFG_SPEED_HIGH);tusb_desc_endpoint_t d=endpoint(0x82,4,1,1);edpt_activate(0,&d);
  CHECK(!XFER_CTL_BASE(2,1)->port_iso.eligible);CHECK(dcd_edpt_xfer(0,0x82,packets[2],4,false));CHECK(_dcd_data.port_iso_work==0);
}
static void wait_miss_and_fifo(void) {
  reset(DCFG_SPEED_HIGH);activate(0x81,4);set_now(1);
  XFER_CTL_BASE(1,1)->port_iso.phase_known=true;XFER_CTL_BASE(1,1)->port_iso.phase=1;
  uint8_t storage[512],data[192];memset(data,0x42,sizeof(data));tu_fifo_t ff;
  CHECK(tu_fifo_config(&ff,storage,sizeof(storage),false));CHECK(tu_fifo_write_n(&ff,data,sizeof(data))==192);
  CHECK(dcd_edpt_xfer_fifo(0,0x81,&ff,192,false));CHECK(XFER_CTL_BASE(1,1)->port_iso.state==PORT_ISO_WAIT);
  CHECK(!dcd_edpt_xfer(0,0x81,packets[1],192,false));
  set_now(10);port_iso_poll(0);CHECK(failures==1);CHECK(tu_fifo_count(&ff)==0);CHECK(writes==0);
  CHECK(XFER_CTL_BASE(1,1)->port_iso.phase==1);
}
static void ack_and_cancel(void) {
  reset(DCFG_SPEED_HIGH);activate(1,4);activate(2,4);set_now(0);
  CHECK(dcd_edpt_xfer(0,1,packets[1],196,false));CHECK(dcd_edpt_xfer(0,2,packets[2],196,false));normalize();
  set_now(2);port_iso_poll(0);CHECK(_dcd_data.port_iso_nak==((1u<<1)|(1u<<2)));
  CHECK(events==0);regs.gintsts|=GINTSTS_BOUTNAKEFF;regs.dctl&=~DCTL_SGONAK;port_iso_poll(0);CHECK(events==0);
  CHECK(!dcd_edpt_xfer(0,1,packets[1],196,false));
  regs.epout[1].ctl&=~EPCTL_EPENA;regs.epout[1].intr=DIEPINT_EPDISD;
  regs.gintsts|=GINTSTS_RXFLVL;port_iso_poll(0);CHECK(events==0);
  regs.gintsts&=~GINTSTS_RXFLVL;port_iso_poll(0);CHECK(events==1);CHECK(_dcd_data.port_iso_nak==(1u<<2));
  CHECK((regs.dctl&DCTL_CGONAK)==0);
  port_iso_cancel(0,2,0);CHECK(_dcd_data.port_iso_nak==0);CHECK((regs.dctl&DCTL_CGONAK)!=0);
  CHECK(_dcd_data.port_iso_work==0);CHECK(!XFER_CTL_BASE(2,0)->port_iso.phase_known);
  dcd_edpt_close_all(0);CHECK(_dcd_data.port_iso_work==0);CHECK(_dcd_data.port_iso_nak==0);
  activate(1,4);CHECK(!XFER_CTL_BASE(1,0)->port_iso.phase_known);
  CHECK(dcd_edpt_xfer(0,1,packets[1],196,false));
  _dcd_data.port_iso_nak=1u<<1;
  handle_bus_reset(0);CHECK(_dcd_data.port_iso_work==0);CHECK(_dcd_data.port_iso_nak==0);
  CHECK(XFER_CTL_BASE(1,0)->port_iso.state==PORT_ISO_IDLE);CHECK(!XFER_CTL_BASE(1,0)->port_iso.phase_known);
}
static void pause_resume(void) {
  reset(DCFG_SPEED_HIGH);activate(1,4);auto_queue=true;requeue_ep=1;
  CHECK(dcd_edpt_xfer(0,1,packets[1],196,false));normalize();
  unsigned good_before=0;
  for(unsigned f=0;f<1500;f++) {
    set_now(f);hardware_ack();port_iso_xfer_t* p=&XFER_CTL_BASE(1,0)->port_iso;
    bool tokens=f>=150 && (f<600 || f>=900);
    unsigned phase=f<900?5:2;
    if(tokens && (f&7)==phase && p->state==PORT_ISO_ARMED && p->target==(f&PORT_ISO_FRAME_MASK) &&
       ((regs.epout[1].ctl>>16)&1)==(f&1))complete_packet(1,f,0,false);
    else {port_iso_poll(0);normalize();}
    if(f==599)good_before=successes;
  }
  CHECK(good_before>20);CHECK(successes>good_before+20);CHECK(failures>10);
  CHECK(XFER_CTL_BASE(1,0)->port_iso.phase==2);
}
static void sof_and_txfe(void) {
  reset(DCFG_SPEED_HIGH);activate(1,4);CHECK(dcd_edpt_xfer(0,1,packets[1],196,false));
  dcd_sof_enable(0,false);CHECK((regs.gintmsk&GINTMSK_SOFM)!=0);port_iso_cancel(0,1,0);CHECK((regs.gintmsk&GINTMSK_SOFM)==0);
  reset(DCFG_SPEED_HIGH);dcd_sof_enable(0,true);activate(1,4);CHECK(dcd_edpt_xfer(0,1,packets[1],196,false));
  port_iso_cancel(0,1,0);CHECK((regs.gintmsk&GINTMSK_SOFM)!=0);
  reset(DCFG_SPEED_HIGH);activate(0x81,4);auto_queue=true;requeue_ep=0x81;
  CHECK(dcd_edpt_xfer(0,0x81,packets[1],192,false));normalize();set_now(1);
  XFER_CTL_BASE(1,1)->port_iso.phase_known=true;XFER_CTL_BASE(1,1)->port_iso.phase=1;
  regs.epin[1].ctl&=~EPCTL_EPENA;regs.diepempmsk|=1u<<1;
  dwc2_diepint_t intr={.value=0};intr.xfer_complete=1;intr.txfifo_empty=1;
  unsigned before=writes;handle_epin_slave(0,1,intr);CHECK(writes==before);
  CHECK(XFER_CTL_BASE(1,1)->port_iso.state==PORT_ISO_WAIT);
}
static void incomplete_and_zlp(void) {
  reset(DCFG_SPEED_HIGH);activate(0x81,4);CHECK(dcd_edpt_xfer(0,0x81,packets[1],192,false));normalize();set_now(1);
  unsigned retry=XFER_CTL_BASE(1,1)->iso_retry,before=writes;
  handle_incomplete_iso_in(0);CHECK(XFER_CTL_BASE(1,1)->iso_retry==retry);CHECK(writes==before);
  CHECK(XFER_CTL_BASE(1,1)->port_iso.target==1);
  port_iso_cancel(0,1,1);handle_incomplete_iso_in(0);CHECK(XFER_CTL_BASE(1,1)->port_iso.state==PORT_ISO_IDLE);
  reset(DCFG_SPEED_HIGH);activate(0x81,1);CHECK(dcd_edpt_xfer(0,0x81,packets[1],24,false));normalize();set_now(1);
  handle_incomplete_iso_in(0);normalize();CHECK(XFER_CTL_BASE(1,1)->iso_retry==0);CHECK(((regs.epin[1].ctl>>16)&1)==0);
  reset(DCFG_SPEED_HIGH);activate(0x81,4);CHECK(dcd_edpt_xfer(0,0x81,packets[1],0,false));normalize();
  dwc2_ep_tsize_t size={.value=regs.epin[1].tsiz};CHECK(size.packet_count==1 && size.xfer_size==0);
}
static void in_abort_order(void) {
  reset(DCFG_SPEED_HIGH);activate(0x81,4);CHECK(dcd_edpt_xfer(0,0x81,packets[1],192,false));normalize();set_now(2);
  port_iso_poll(0);CHECK(XFER_CTL_BASE(1,1)->port_iso.state==PORT_ISO_IN_NAK);CHECK((regs.epin[1].ctl&EPCTL_EPDIS)==0);
  port_iso_poll(0);CHECK((regs.epin[1].ctl&EPCTL_EPDIS)==0 && events==0);
  regs.daint=1u<<1;regs.epin[1].intr=DIEPINT_INEPNE;handle_ep_irq(0,TUSB_DIR_IN);regs.epin[1].intr=0;
  port_iso_poll(0);CHECK((regs.epin[1].ctl&EPCTL_EPDIS)!=0);
  regs.epin[1].intr=DIEPINT_EPDISD;regs.epin[1].ctl&=~EPCTL_EPENA;
  handle_ep_irq(0,TUSB_DIR_IN);regs.epin[1].intr=0;port_iso_poll(0);
  CHECK(XFER_CTL_BASE(1,1)->port_iso.state==PORT_ISO_FLUSH_START);
  regs.grstctl=0;port_iso_poll(0);CHECK((regs.grstctl&GRSTCTL_TXFFLSH)==0 && events==0);
  regs.grstctl=GRSTCTL_AHBIDL|GRSTCTL_RXFFLSH;port_iso_poll(0);CHECK((regs.grstctl&GRSTCTL_TXFFLSH)==0);
  regs.grstctl=GRSTCTL_AHBIDL;port_iso_poll(0);CHECK((regs.grstctl&GRSTCTL_TXFFLSH)!=0 && events==0);
  port_iso_poll(0);CHECK(events==0);regs.grstctl=GRSTCTL_AHBIDL;port_iso_poll(0);CHECK(events==1 && failures==1);
}
static void reserved_fifo_once(void) {
  for(unsigned limit=0;limit<=192;limit+=192) {
    reset(DCFG_SPEED_HIGH);activate(0x81,4);write_limit=limit;
    uint8_t storage[512],data[192];memset(data,0x5a,sizeof(data));tu_fifo_t ff;
    CHECK(tu_fifo_config(&ff,storage,sizeof(storage),false));CHECK(tu_fifo_write_n(&ff,data,192)==192);
    CHECK(dcd_edpt_xfer_fifo(0,0x81,&ff,192,false));normalize();
    CHECK(tu_fifo_count(&ff)==192-limit);CHECK(tu_fifo_write_n(&ff,data,192)==192);
    for(unsigned f=2;f<20 && events==0;f++){set_now(f);hardware_ack();port_iso_poll(0);normalize();}
    CHECK(events==1 && failures==1);CHECK(tu_fifo_count(&ff)==192);
  }
}
int main(void) {
  scope();wait_miss_and_fifo();ack_and_cancel();sof_and_txfe();incomplete_and_zlp();in_abort_order();reserved_fifo_once();pause_resume();
  for(unsigned ep=1;ep<=0x81;ep+=0x80)for(unsigned phase=0;phase<8;phase++) {
    stream(ep,phase,100,0);stream(ep,phase,16378,3);stream(ep,phase,32760,9);
  }
  CHECK(locks==0);printf("PASS actual DWC2 Slave ISO scheduler (%u assertions)\n",checks);return 0;
}
