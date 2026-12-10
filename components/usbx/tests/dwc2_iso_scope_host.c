// SPDX-License-Identifier: MIT
// Current production endpoint bytes, actual DCD activation and request lifecycle.
#include "actual_endpoint_cases.inc"
static void scope_fresh(unsigned speed) {
  reset(speed);
}
static tusb_desc_endpoint_t from_case(const actual_ep_case_t* c) {
  tusb_desc_endpoint_t d;memcpy(&d,c->raw,sizeof(d));return d;
}
static void real_feedback_no_poll(void) {
  const actual_ep_case_t* c=NULL;
  for(unsigned i=0;i<ACTUAL_EP_COUNT;i++)if(strcmp(actual_eps[i].group,"AUDIO")==0 && actual_eps[i].raw[2]==0x82)c=&actual_eps[i];
  CHECK(c!=NULL);CHECK(c->raw[3]==0x01 && c->raw[4]==4 && c->raw[6]==4);
  scope_fresh(DCFG_SPEED_HIGH);tusb_desc_endpoint_t d=from_case(c);edpt_activate(0,&d);
  // Activation writes W1C; the plain native register backing must emulate it.
  regs.epin[2].intr=0;normalize();
  const bool eligible=XFER_CTL_BASE(2,1)->port_iso.eligible;
  auto_queue=true;requeue_ep=0x82;
  CHECK(dcd_edpt_xfer(0,0x82,packets[2],4,false));
  const uint32_t work=_dcd_data.port_iso_work;
  for(unsigned f=0;f<512;f++){set_now(f);hardware_ack();port_iso_poll(0);normalize();}
  printf("REAL_UAC1_FB attrs01 MPS4 I4: eligible=%u private_work=%u FAILED=%u\n",eligible,(unsigned)work,failures);
  CHECK(!eligible);CHECK(work==0);CHECK(failures==0);
}
static void real_matrix(void) {
  for(unsigned i=0;i<ACTUAL_EP_COUNT;i++)for(unsigned full=0;full<2;full++){
    scope_fresh(full?DCFG_SPEED_FULL_30_60MHZ:DCFG_SPEED_HIGH);
    tusb_desc_endpoint_t d=from_case(&actual_eps[i]);edpt_activate(0,&d);
    CHECK(XFER_CTL_BASE(tu_edpt_number(d.bEndpointAddress),tu_edpt_dir(d.bEndpointAddress))->port_iso.eligible==(!full && actual_eps[i].expected_hs));
  }
  // Extend actual asynchronous data bytes through all sync encodings. Only
  // sync0 is newly excluded; adaptive/synchronous data retains the old scope.
  for(unsigned sync=0;sync<4;sync++){
    scope_fresh(DCFG_SPEED_HIGH);tusb_desc_endpoint_t d=endpoint(1,4,TUSB_XFER_ISOCHRONOUS,0);
    d.bmAttributes.sync=sync;edpt_activate(0,&d);
    CHECK(XFER_CTL_BASE(1,0)->port_iso.eligible==(sync!=0));
  }
}
int main(void) {
  real_feedback_no_poll();real_matrix();
  // These real-data paths are relevant to the changed guard; do not rerun the
  // unrelated full51k suite. The fixture uses actual ASYNC attributes05.
  stream(1,5,0,0);stream(0x81,3,0,0);
  printf("PASS actual-descriptor scope %u assertions, %zu endpoint fixtures\n",checks,ACTUAL_EP_COUNT);return 0;
}
