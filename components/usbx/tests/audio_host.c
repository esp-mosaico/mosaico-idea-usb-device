// SPDX-License-Identifier: Apache-2.0
// Production UAC1 AUDIO/UAC2 DISPLAY descriptors, controls and actual callback state.
#include "usbx_priv.h"
#include "usbx_audio_control.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
tusb_speed_t tud_speed_get(void) { return TUSB_SPEED_HIGH; }
#define CHECK(condition) do { checks++; if (!(condition)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #condition); abort(); } } while (0)
static uint8_t reply[16];
static uint16_t reply_size;
static struct {
    usbx_audio_control_t control;
    bool host_mute, mic_host_mute, spk_local_mute;
    uint8_t volume;
    void *spk;
} a;
static unsigned volume_calls, mute_calls;
static uint8_t codec_volume;
static bool codec_muted;
static void apply_spk_mute(void) { mute_calls++; codec_muted=a.spk_local_mute || a.host_mute; }
static void esp_codec_dev_set_out_vol(void *codec, unsigned volume)
{ CHECK(codec==a.spk && volume<=100); codec_volume=(uint8_t)volume; volume_calls++; }
#include "audio_callbacks.inc"
#include "display_uac2_baseline.h"
#include "display_configuration_0346.h"
#include "audio_configuration_0346.h"

int esp_read_mac(uint8_t *p, int type)
{
    (void)type;
    memcpy(p, "123456", 6);
    return 0;
}
const char *usbx_net_mac_string(void) { return "313233343536"; }
bool tud_audio_buffer_and_schedule_control_xfer(uint8_t rhport, const tusb_control_request_t *request,
                                               void *data, uint16_t length)
{
    CHECK(rhport == 0 && request && length <= sizeof(reply));
    reply_size = length < tu_le16toh(request->wLength) ? length : tu_le16toh(request->wLength);
    memcpy(reply, data, reply_size);
    return true;
}
static uint16_t le16(const uint8_t *p) { return p[0] | (uint16_t)p[1] << 8; }
static tusb_control_request_t req(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length)
{
    return (tusb_control_request_t){.bmRequestType = type, .bRequest = request,
                                  .wValue = value, .wIndex = index, .wLength = length};
}
static void descriptors(usbx_mode_t mode)
{
    CHECK(UAC1_HS_STREAM_INTERVAL==TEST_EXPECT_UAC1_INTERVAL);
    g_usbx_desc_mode = mode;
    const bool uac2=mode==USBX_DISPLAY;
    const tusb_desc_device_t *device=(const tusb_desc_device_t *)tud_descriptor_device_cb();
    CHECK(tu_le16toh(device->idProduct)==(uac2 ? 0x2986 : 0x82a5));
    const uint8_t *p = tud_descriptor_configuration_cb(0);
    size_t size = le16(p+2), off = 0;
    unsigned formats=0, features=0, data_eps=0, feedback_eps=0, headers=0, clocks=0;
    unsigned baseline_differences=0;
    bool audio_experiment_fields[sizeof(audio_configuration_0346)]={0};
    uint8_t interface = 0xff, subclass = 0;
    while (off < size) {
        const uint8_t *d=p+off;
        CHECK(d[0]>=2 && off+d[0]<=size);
        if (d[1]==TUSB_DESC_INTERFACE) {
            interface=d[2]; subclass=d[5]==TUSB_CLASS_AUDIO ? d[6] : 0;
            if (subclass) CHECK(d[7]==(uac2 ? AUDIO_INT_PROTOCOL_CODE_V2 : AUDIO_INT_PROTOCOL_CODE_V1));
        }
        if (d[1]==TUSB_DESC_CS_INTERFACE && subclass==AUDIO_SUBCLASS_CONTROL) {
            if (d[2]==AUDIO10_CS_AC_INTERFACE_HEADER) {
                if (uac2) {
                    CHECK(d[0]==9 && le16(d+3)==0x0200 && le16(d+6)==d[0]+UAC2_CS_AC_TOTAL_LEN);
                } else {
                    CHECK(d[0]==10 && le16(d+3)==0x0100 && d[7]==2);
                    CHECK(d[8]==interface+1 && d[9]==interface+2 && le16(d+5)==d[0]+UAC_CS_AC_TOTAL_LEN);
                }
                headers++;
            } else if (uac2 && d[2]==AUDIO_CS_AC_INTERFACE_CLOCK_SOURCE) {
                CHECK(d[0]==8 && d[3]==UAC2_ENTITY_CLOCK && d[4]==3 && d[5]==7); clocks++;
            } else if (d[2]==AUDIO10_CS_AC_INTERFACE_FEATURE_UNIT) {
                if (uac2) {
                    CHECK(d[0]==18 && d[5]==(d[3]==UAC2_ENTITY_SPK_FEATURE_UNIT ? 15 : 3));
                    for (int i=6;i<17;i++) CHECK(d[i]==0); // master control high bytes + absent channel controls
                } else {
                    CHECK(d[0]==TUD_AUDIO10_DESC_FEATURE_UNIT_LEN(2) && d[5]==2);
                    CHECK(le16(d+6)==(d[3]==UAC_ENTITY_SPK_FEATURE_UNIT ? 3 : 1));
                    CHECK(le16(d+8)==0 && le16(d+10)==0);
                }
                features++;
            }
        }
        if (d[1]==TUSB_DESC_CS_INTERFACE && subclass==AUDIO_SUBCLASS_STREAMING &&
            d[2]==AUDIO10_CS_AS_INTERFACE_FORMAT_TYPE) {
            if (uac2) CHECK(d[0]==6 && d[3]==AUDIO_FORMAT_TYPE_I && d[4]==2 && d[5]==16);
            else {
                CHECK(d[0]==11 && d[3]==AUDIO10_FORMAT_TYPE_I && d[4]==2 && d[5]==2 && d[6]==16);
                CHECK(d[7]==1 && (d[8] | (uint32_t)d[9]<<8 | (uint32_t)d[10]<<16)==48000);
            }
            formats++;
        }
        if (d[1]==TUSB_DESC_ENDPOINT && subclass==AUDIO_SUBCLASS_STREAMING) {
            CHECK(d[0]==(uac2 ? 7 : 9));
            if ((d[3]&0x0c)==TUSB_ISO_EP_ATT_ASYNCHRONOUS) {
                CHECK(le16(d+4)==(uac2 || UAC1_HS_STREAM_INTERVAL==1 ? 28 : 196));
                CHECK(d[6]==(uac2 ? 1 : UAC1_HS_STREAM_INTERVAL));
                if (!uac2) {
                    CHECK(off+6<sizeof(audio_experiment_fields));
                    audio_experiment_fields[off+4]=audio_experiment_fields[off+6]=true;
                }
                if (!uac2) CHECK(d[7]==0 && d[8]==((d[2]&0x80) ? 0 : USBX_AUDIO_EP_FB));
                data_eps++;
            } else {
                CHECK(le16(d+4)==4 && d[6]==4);
                CHECK(d[3]==(uac2 ? (TUSB_XFER_ISOCHRONOUS|TUSB_ISO_EP_ATT_EXPLICIT_FB) : TUSB_XFER_ISOCHRONOUS));
                if (!uac2) CHECK(d[8]==0);
                feedback_eps++;
            }
        }
        off+=d[0];
    }
    CHECK(off==size && formats==2 && features==2 && data_eps==2 && feedback_eps==1 && headers==1);
    CHECK(clocks==(uac2 ? 1u : 0u));
    if (uac2) {
        CHECK(size==sizeof(display_configuration_0346));
        CHECK(!memcmp(p,display_configuration_0346,size));
        const size_t prefix=TUD_CONFIG_DESC_LEN+TUD_VENDOR_DESC_LEN+TUD_HID_DESC_LEN;
        CHECK(size-prefix==sizeof(display_uac2_baseline));
        // The five intended differences remove unsupported channel/mic-gain masks;
        // every other UAC2 field retains the verified PC descriptor contract.
        for (size_t i=0;i<sizeof(display_uac2_baseline);i++)
            if (p[prefix+i]!=display_uac2_baseline[i]) {
                CHECK(display_uac2_baseline[i]==15 && (p[prefix+i]==0 || p[prefix+i]==3));
                baseline_differences++;
            }
        CHECK(baseline_differences==5);
    } else {
        CHECK(size==sizeof(audio_configuration_0346));
        for (size_t i=0;i<size;i++)if (p[i]!=audio_configuration_0346[i]) {
            CHECK(UAC1_HS_STREAM_INTERVAL==4 && audio_experiment_fields[i]);
            baseline_differences++;
        }
        CHECK(baseline_differences==(UAC1_HS_STREAM_INTERVAL==1 ? 0u : 4u));
    }
}
static void controls(uint8_t interface, uint8_t speaker, uint8_t microphone)
{
    usbx_audio_control_t state = {0};
    tusb_control_request_t r = req(0xa1, AUDIO10_CS_REQ_GET_CUR, AUDIO10_FU_CTRL_VOLUME << 8,
                                  UAC_ENTITY_SPK_FEATURE_UNIT << 8 | interface, 2);
    CHECK(usbx_audio_control_get(0, &r, &state, interface) && reply_size == 2 && le16(reply) == 0);
    const uint8_t requests[] = {AUDIO10_CS_REQ_GET_MIN, AUDIO10_CS_REQ_GET_MAX, AUDIO10_CS_REQ_GET_RES};
    const int16_t expected[] = {-50*256, 0, 256};
    for (unsigned i=0; i<sizeof(requests); i++) {
        r.bRequest=requests[i];
        CHECK(usbx_audio_control_get(0,&r,&state,interface) && (int16_t)le16(reply)==expected[i]);
    }
    r.bmRequestType=0x21; r.bRequest=AUDIO10_CS_REQ_SET_CUR;
    const uint8_t volume[] = {0, 0xe7}; /* -25 dB */
    CHECK(usbx_audio_control_set(&r,volume,&state,interface) && state.speaker_db==-25*256);
    r.wLength=1;
    CHECK(!usbx_audio_control_set(&r,volume,&state,interface));
    r.wLength=2;
    const uint8_t invalid_volume[] = {1,0};
    CHECK(!usbx_audio_control_set(&r,invalid_volume,&state,interface));
    r.wValue=AUDIO10_FU_CTRL_MUTE << 8; r.wLength=1;
    const uint8_t mute=1;
    CHECK(usbx_audio_control_set(&r,&mute,&state,interface) && state.speaker_mute==1 && state.microphone_mute==0);
    r.wIndex=UAC_ENTITY_MIC_FEATURE_UNIT << 8 | interface;
    CHECK(usbx_audio_control_set(&r,&mute,&state,interface) && state.microphone_mute==1);
    r.bmRequestType=0xa1; r.bRequest=AUDIO10_CS_REQ_GET_CUR;
    CHECK(usbx_audio_control_get(0,&r,&state,interface) && reply_size==1 && reply[0]==1);
    r.wValue=AUDIO10_FU_CTRL_VOLUME << 8; r.wLength=2;
    CHECK(!usbx_audio_control_get(0,&r,&state,interface)); /* gain is not advertised */
    r.wIndex=UAC_ENTITY_SPK_FEATURE_UNIT << 8 | interface; r.wValue|=1;
    CHECK(!usbx_audio_control_get(0,&r,&state,interface)); /* channel controls are not advertised */
    r.wValue&=0xff00; r.wIndex^=1;
    CHECK(!usbx_audio_control_get(0,&r,&state,interface));
    const uint8_t rate[] = {U24_TO_U8S_LE(48000)};
    for (int i=0; i<2; i++) {
        r=req(0x22,AUDIO10_CS_REQ_SET_CUR,AUDIO10_EP_CTRL_SAMPLING_FREQ << 8,i ? microphone : speaker,3);
        CHECK(usbx_audio_rate_set(&r,rate,speaker,microphone));
        const uint8_t unsupported_rate[]={U24_TO_U8S_LE(44100)};
        CHECK(!usbx_audio_rate_set(&r,unsupported_rate,speaker,microphone));
        r.bmRequestType=0xa2; r.bRequest=AUDIO10_CS_REQ_GET_CUR;
        CHECK(usbx_audio_rate_get(0,&r,speaker,microphone) && reply_size==3 && !memcmp(reply,rate,3));
        r.wLength=4;
        CHECK(!usbx_audio_rate_get(0,&r,speaker,microphone));
    }
    r=req(0x22,AUDIO10_CS_REQ_SET_CUR,AUDIO10_EP_CTRL_SAMPLING_FREQ << 8,0x8f,3);
    CHECK(!usbx_audio_rate_set(&r,rate,speaker,microphone));
}
static void callback_controls(usbx_mode_t mode)
{
    g_usbx_desc_mode=mode;
    const bool uac2=mode==USBX_DISPLAY;
    const uint8_t interface=usbx_desc_audio_itf();
    const uint8_t get=uac2 ? AUDIO_CS_REQ_CUR : AUDIO10_CS_REQ_GET_CUR;
    const uint8_t set=uac2 ? AUDIO_CS_REQ_CUR : AUDIO10_CS_REQ_SET_CUR;
    memset(&a,0,sizeof(a)); a.spk=(void *)1; a.volume=100;
    volume_calls=mute_calls=0;
    tusb_control_request_t r=req(0x21,set,AUDIO_FU_CTRL_VOLUME<<8,UAC_ENTITY_SPK_FEATURE_UNIT<<8|interface,2);
    const uint8_t minus25[]={0,0xe7}, zero[]={0,0};
    CHECK(tud_audio_set_req_entity_cb(0,&r,(uint8_t *)minus25));
    CHECK(a.control.speaker_db==-25*256 && a.volume==50 && codec_volume==50 && volume_calls==1);
    r.bmRequestType=0xa1; r.bRequest=get;
    CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==2 && (int16_t)le16(reply)==-25*256);
    r=req(0x21,set,AUDIO_FU_CTRL_MUTE<<8,UAC_ENTITY_SPK_FEATURE_UNIT<<8|interface,1);
    uint8_t mute=1;
    CHECK(tud_audio_set_req_entity_cb(0,&r,&mute) && a.host_mute && codec_muted && mute_calls==1);
    r.wIndex=UAC_ENTITY_MIC_FEATURE_UNIT<<8|interface;
    CHECK(tud_audio_set_req_entity_cb(0,&r,&mute) && a.mic_host_mute && a.host_mute);
    mute=0;
    CHECK(tud_audio_set_req_entity_cb(0,&r,&mute) && !a.mic_host_mute && a.host_mute);
    r.bmRequestType=0xa1; r.bRequest=get;
    CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==1 && reply[0]==0);
    r=req(0x21,set,AUDIO_FU_CTRL_VOLUME<<8,UAC_ENTITY_MIC_FEATURE_UNIT<<8|interface,2);
    CHECK(!tud_audio_set_req_entity_cb(0,&r,(uint8_t *)minus25)); // no gain is advertised
    r.wIndex=UAC_ENTITY_SPK_FEATURE_UNIT<<8|interface; r.wValue|=1;
    CHECK(!tud_audio_set_req_entity_cb(0,&r,(uint8_t *)minus25)); // no channel DSP is advertised
    r.wValue&=0xff00; r.wIndex^=1;
    CHECK(!tud_audio_set_req_entity_cb(0,&r,(uint8_t *)minus25));
    r=req(0x21,set,AUDIO_FU_CTRL_VOLUME<<8,UAC_ENTITY_SPK_FEATURE_UNIT<<8|interface,2);
    CHECK(tud_audio_set_req_entity_cb(0,&r,(uint8_t *)zero) && a.volume==100 && codec_volume==100);
    r=req(0x22,AUDIO10_CS_REQ_SET_CUR,AUDIO10_EP_CTRL_SAMPLING_FREQ<<8,
          uac2 ? USBX_DISP_EP_AUDIO_OUT : USBX_AUDIO_EP_OUT,3);
    const uint8_t rate24[]={U24_TO_U8S_LE(48000)};
    CHECK(tud_audio_set_req_ep_cb(0,&r,(uint8_t *)rate24)==!uac2);
    if (!uac2) {
        r.bmRequestType=0xa2; r.bRequest=AUDIO10_CS_REQ_GET_CUR;
        CHECK(tud_audio_get_req_ep_cb(0,&r) && reply_size==3 && !memcmp(reply,rate24,3));
    } else {
        r=req(0xa1,AUDIO_CS_REQ_CUR,AUDIO_CS_CTRL_SAM_FREQ<<8,UAC2_ENTITY_CLOCK<<8|interface,4);
        const uint8_t rate32[]={U32_TO_U8S_LE(48000)};
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==4 && !memcmp(reply,rate32,4));
        r.bRequest=AUDIO_CS_REQ_RANGE; r.wLength=2;
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==2 && le16(reply)==1);
        r.wLength=14;
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==14 && le16(reply)==1);
        CHECK(!memcmp(reply+2,rate32,4) && !memcmp(reply+6,rate32,4) && le16(reply+10)==0 && le16(reply+12)==0);
        r.bRequest=AUDIO_CS_REQ_CUR; r.wValue=AUDIO_CS_CTRL_CLK_VALID<<8; r.wLength=1;
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==1 && reply[0]==1);
        r=req(0x21,AUDIO_CS_REQ_CUR,AUDIO_CS_CTRL_SAM_FREQ<<8,UAC2_ENTITY_CLOCK<<8|interface,4);
        CHECK(tud_audio_set_req_entity_cb(0,&r,(uint8_t *)rate32));
        const uint8_t invalid[]={U32_TO_U8S_LE(44100)};
        CHECK(!tud_audio_set_req_entity_cb(0,&r,(uint8_t *)invalid));
        r=req(0xa1,AUDIO_CS_REQ_RANGE,AUDIO_FU_CTRL_VOLUME<<8,UAC2_ENTITY_SPK_FEATURE_UNIT<<8|interface,2);
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==2 && le16(reply)==1);
        r.wLength=8;
        CHECK(tud_audio_get_req_entity_cb(0,&r) && reply_size==8 && (int16_t)le16(reply+2)==-50*256 &&
              le16(reply+4)==0 && le16(reply+6)==256);
        r.bRequest=AUDIO10_CS_REQ_GET_CUR;
        CHECK(!tud_audio_get_req_entity_cb(0,&r)); // reject the other protocol
    }
}
int main(void)
{
    descriptors(USBX_AUDIO);
    descriptors(USBX_DISPLAY);
    controls(USBX_AUDIO_ITF_CTRL,USBX_AUDIO_EP_OUT,USBX_AUDIO_EP_IN);
    callback_controls(USBX_AUDIO);
    callback_controls(USBX_DISPLAY);
    printf("PASS AUDIO UAC1/DISPLAY UAC2 descriptors, production callbacks and applied state (%u checks)\n",checks);
    return 0;
}
