// SPDX-License-Identifier: Apache-2.0
// Real TinyUSB format parsing, service-period sizing and HS feedback. No USB IO.
#include "usbx_priv.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_device_patched.c"

static unsigned checks, sent;
static uint8_t feedback_wire[4];
static const char *scenario;
static tusb_speed_t link_speed=TUSB_SPEED_HIGH;
#define CHECK(condition) do { checks++;if(!(condition)){fprintf(stderr,"FAIL %s line %d: %s\n",scenario,__LINE__,#condition);exit(1);} } while(0)
tusb_speed_t tud_speed_get(void) { return link_speed; }
bool usbd_edpt_xfer(uint8_t rhport,uint8_t ep,uint8_t *buffer,uint16_t length,bool in_isr)
{
    (void)in_isr;
    CHECK(rhport==0 && ep==_audiod_fct[0].ep_fb && length<=4);
    sent=length;memcpy(feedback_wire,buffer,length);return true;
}
int esp_read_mac(uint8_t *p,int type) { (void)type;memcpy(p,"123456",6);return 0; }
const char *usbx_net_mac_string(void) { return "313233343536"; }
static uint16_t le16(const uint8_t *p) { return p[0]|(uint16_t)p[1]<<8; }

static void mode(usbx_mode_t mode)
{
    CHECK(UAC1_HS_STREAM_INTERVAL==TEST_EXPECT_UAC1_INTERVAL);
    scenario=mode==USBX_AUDIO ? "AUDIO service parameters" : "DISPLAY service parameters";
    audiod_init();g_usbx_desc_mode=mode;
    const uint8_t *config=tud_descriptor_configuration_cb(0),*control=NULL,*capture_alt=NULL,*in=NULL,*out=NULL,*fb=NULL;
    size_t length=le16(config+2);
    uint8_t subclass=0,number=0;
    for(size_t offset=0;offset<length;offset+=config[offset]) {
        const uint8_t *p=config+offset;CHECK(p[0]>=2 && offset+p[0]<=length);
        if(p[1]==TUSB_DESC_INTERFACE) {
            number=p[2];subclass=p[5]==TUSB_CLASS_AUDIO ? p[6] : 0;
            if(subclass==AUDIO_SUBCLASS_CONTROL)control=p;
            if(subclass==AUDIO_SUBCLASS_STREAMING && number==usbx_desc_audio_itf()+2 && p[3]==1)capture_alt=p;
        } else if(p[1]==TUSB_DESC_ENDPOINT && subclass==AUDIO_SUBCLASS_STREAMING) {
            if((p[3]&0x0c)==TUSB_ISO_EP_ATT_ASYNCHRONOUS) {
                if(p[2]&0x80)in=p;else out=p;
            } else fb=p;
        }
    }
    CHECK(control && capture_alt && in && out && fb);
    unsigned interval=mode==USBX_AUDIO ? UAC1_HS_STREAM_INTERVAL : 1;
    unsigned expected_interval_ticks=interval==4 ? 8 : 1;
    unsigned nominal=interval==4 ? 192 : 24;
    CHECK(in[6]==interval && out[6]==interval && le16(in+4)==nominal+4 && le16(out+4)==nominal+4);
    CHECK(le16(fb+4)==4 && fb[6]==4);
    CHECK(CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX==196 && CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX==196);
    CHECK(sizeof(lin_buf_in.buf_1)==196 && sizeof(lin_buf_out.buf_1)==196);

    audiod_function_t *audio=&_audiod_fct[0];
    audio->p_desc=control;audio->rhport=0;
    // These assignments are the exact descriptor fields used by SET_INTERFACE.
    audio->interval_tx=in[6];audio->ep_in_sz=le16(in+4);audio->ep_out_sz=le16(out+4);
    audio->ep_fb=fb[2];audio->feedback.frame_shift=fb[6]-1;
    audiod_parse_flow_control_params(audio,capture_alt);
    if(mode==USBX_DISPLAY)audio->sample_rate_tx=48000; // its fixed clock is negotiated separately by UAC2 requests
    CHECK(audio->n_channels_tx==2 && audio->n_bytes_per_sample_tx==2 && audio->sample_rate_tx==48000);
    CHECK(audiod_calc_tx_packet_sz(audio));
    CHECK(audio->packet_sz_tx[0]==nominal-4 && audio->packet_sz_tx[1]==nominal && audio->packet_sz_tx[2]==nominal+4);
    CHECK((1U<<(audio->interval_tx-1))==expected_interval_ticks);
    uint16_t threshold=tu_fifo_depth(&audio->ep_in_ff)/2;
    for(unsigned n=0;n<16;n++)CHECK(audiod_tx_packet_size(audio->packet_sz_tx,threshold,
        tu_fifo_depth(&audio->ep_in_ff),threshold,audio->ep_in_sz)==nominal);
    CHECK(audiod_tx_packet_size(audio->packet_sz_tx,0,tu_fifo_depth(&audio->ep_in_ff),threshold,audio->ep_in_sz)==0);

    // Feedback units stay samples/microframe when the data interval becomes 1 ms.
    CHECK(audiod_fb_params_prepare(0,1));
    CHECK(audio->feedback.compute_method==AUDIO_FEEDBACK_METHOD_FIFO_COUNT);
    CHECK(audio->feedback.compute.fifo_count.nom_value==(6U<<16));
    CHECK(audio->feedback.frame_shift==3);
    audiod_fb_fifo_count_update(audio,audio->feedback.compute.fifo_count.fifo_lvl_thr);
    CHECK(audio->feedback.value==(6U<<16));
    CHECK(audiod_fb_send(0,false) && sent==4 && !memcmp(feedback_wire,"\x00\x00\x06\x00",4));
    printf("PASS %s: bInterval=%u, packets=%u..%u B, feedback=6 samples/microframe\n",
           scenario,interval,audio->packet_sz_tx[0],audio->packet_sz_tx[2]);
}
int main(void)
{
    mode(USBX_AUDIO);mode(USBX_DISPLAY);
    printf("PASS actual TinyUSB service-period/feedback parameters (%u checks)\n",checks);
    return 0;
}
