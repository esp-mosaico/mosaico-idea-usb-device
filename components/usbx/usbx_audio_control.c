// SPDX-License-Identifier: Apache-2.0
// UAC1 and UAC2 control protocols, kept separate from codec and DMA ownership.
#include "usbx_audio_control.h"
#include "usbx_uac_desc.h"

static bool feature_request(const tusb_control_request_t *request, uint8_t interface)
{
    return request && request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
           request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE &&
           tu_u16_low(tu_le16toh(request->wIndex)) == interface &&
           tu_u16_low(tu_le16toh(request->wValue)) == 0;
}

bool usbx_audio_control_get(uint8_t rhport, const tusb_control_request_t *request,
                            const usbx_audio_control_t *control, uint8_t interface)
{
    if (!control || !feature_request(request, interface) ||
        request->bmRequestType_bit.direction != TUSB_DIR_IN)
        return false;
    uint8_t entity = tu_u16_high(tu_le16toh(request->wIndex));
    uint8_t selector = tu_u16_high(tu_le16toh(request->wValue));
    if (selector == AUDIO10_FU_CTRL_MUTE && request->bRequest == AUDIO10_CS_REQ_GET_CUR &&
        tu_le16toh(request->wLength) == 1) {
        uint8_t mute;
        if (entity == UAC_ENTITY_SPK_FEATURE_UNIT)
            mute = control->speaker_mute;
        else if (entity == UAC_ENTITY_MIC_FEATURE_UNIT)
            mute = control->microphone_mute;
        else
            return false;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &mute, sizeof(mute));
    }
    if (entity != UAC_ENTITY_SPK_FEATURE_UNIT || selector != AUDIO10_FU_CTRL_VOLUME ||
        tu_le16toh(request->wLength) != 2)
        return false;
    int16_t value;
    switch (request->bRequest) {
    case AUDIO10_CS_REQ_GET_CUR: value = control->speaker_db; break;
    case AUDIO10_CS_REQ_GET_MIN: value = USBX_AUDIO_VOLUME_MIN_DB * 256; break;
    case AUDIO10_CS_REQ_GET_MAX: value = 0; break;
    case AUDIO10_CS_REQ_GET_RES: value = 256; break;
    default: return false;
    }
    uint16_t wire = tu_htole16((uint16_t)value);
    return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &wire, sizeof(wire));
}

bool usbx_audio_control_set(const tusb_control_request_t *request, const uint8_t *buffer,
                            usbx_audio_control_t *control, uint8_t interface)
{
    if (!control || !buffer || !feature_request(request, interface) ||
        request->bmRequestType_bit.direction != TUSB_DIR_OUT || request->bRequest != AUDIO10_CS_REQ_SET_CUR)
        return false;
    uint8_t entity = tu_u16_high(tu_le16toh(request->wIndex));
    uint8_t selector = tu_u16_high(tu_le16toh(request->wValue));
    if (selector == AUDIO10_FU_CTRL_MUTE && tu_le16toh(request->wLength) == 1 && buffer[0] <= 1) {
        if (entity == UAC_ENTITY_SPK_FEATURE_UNIT)
            control->speaker_mute = buffer[0];
        else if (entity == UAC_ENTITY_MIC_FEATURE_UNIT)
            control->microphone_mute = buffer[0];
        else
            return false;
        return true;
    }
    if (entity == UAC_ENTITY_SPK_FEATURE_UNIT && selector == AUDIO10_FU_CTRL_VOLUME &&
        tu_le16toh(request->wLength) == 2) {
        int16_t value = (int16_t)((uint16_t)buffer[0] | (uint16_t)buffer[1] << 8);
        if (value < USBX_AUDIO_VOLUME_MIN_DB * 256 || value > 0)
            return false;
        control->speaker_db = value;
        return true;
    }
    return false;
}

bool usbx_audio2_control_get(uint8_t rhport, const tusb_control_request_t *request,
                             const usbx_audio_control_t *control, uint8_t interface)
{
    if (!control || !feature_request(request, interface) ||
        request->bmRequestType_bit.direction != TUSB_DIR_IN)
        return false;
    const uint8_t entity = tu_u16_high(tu_le16toh(request->wIndex));
    const uint8_t selector = tu_u16_high(tu_le16toh(request->wValue));
    const uint16_t length = tu_le16toh(request->wLength);
    if (entity == UAC2_ENTITY_CLOCK) {
        if (selector == AUDIO_CS_CTRL_SAM_FREQ && request->bRequest == AUDIO_CS_REQ_CUR && length == 4) {
            uint32_t rate = tu_htole32(UAC_SAMPLE_RATE);
            return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &rate, sizeof(rate));
        }
        if (selector == AUDIO_CS_CTRL_SAM_FREQ && request->bRequest == AUDIO_CS_REQ_RANGE && length >= 2) {
            const uint8_t range[] = {U16_TO_U8S_LE(1), U32_TO_U8S_LE(UAC_SAMPLE_RATE),
                                     U32_TO_U8S_LE(UAC_SAMPLE_RATE), U32_TO_U8S_LE(0)};
            return tud_audio_buffer_and_schedule_control_xfer(rhport, request, (void *)range, sizeof(range));
        }
        if (selector == AUDIO_CS_CTRL_CLK_VALID && request->bRequest == AUDIO_CS_REQ_CUR && length == 1) {
            uint8_t valid = 1;
            return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &valid, sizeof(valid));
        }
        return false;
    }
    if (selector == AUDIO_FU_CTRL_MUTE && request->bRequest == AUDIO_CS_REQ_CUR && length == 1) {
        uint8_t mute;
        if (entity == UAC2_ENTITY_SPK_FEATURE_UNIT)
            mute = control->speaker_mute;
        else if (entity == UAC2_ENTITY_MIC_FEATURE_UNIT)
            mute = control->microphone_mute;
        else
            return false;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &mute, sizeof(mute));
    }
    if (entity != UAC2_ENTITY_SPK_FEATURE_UNIT || selector != AUDIO_FU_CTRL_VOLUME)
        return false;
    if (request->bRequest == AUDIO_CS_REQ_CUR && length == 2) {
        uint16_t value = tu_htole16((uint16_t)control->speaker_db);
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &value, sizeof(value));
    }
    if (request->bRequest == AUDIO_CS_REQ_RANGE && length >= 2) {
        const uint8_t range[] = {U16_TO_U8S_LE(1), U16_TO_U8S_LE((uint16_t)(USBX_AUDIO_VOLUME_MIN_DB * 256)),
                                 U16_TO_U8S_LE(0), U16_TO_U8S_LE(256)};
        return tud_audio_buffer_and_schedule_control_xfer(rhport, request, (void *)range, sizeof(range));
    }
    return false;
}

bool usbx_audio2_control_set(const tusb_control_request_t *request, const uint8_t *buffer,
                             usbx_audio_control_t *control, uint8_t interface)
{
    if (!control || !buffer || !feature_request(request, interface) ||
        request->bmRequestType_bit.direction != TUSB_DIR_OUT || request->bRequest != AUDIO_CS_REQ_CUR)
        return false;
    const uint8_t entity = tu_u16_high(tu_le16toh(request->wIndex));
    const uint8_t selector = tu_u16_high(tu_le16toh(request->wValue));
    const uint16_t length = tu_le16toh(request->wLength);
    if (entity == UAC2_ENTITY_CLOCK && selector == AUDIO_CS_CTRL_SAM_FREQ && length == 4) {
        const uint32_t rate = (uint32_t)buffer[0] | (uint32_t)buffer[1] << 8 |
                              (uint32_t)buffer[2] << 16 | (uint32_t)buffer[3] << 24;
        return rate == UAC_SAMPLE_RATE;
    }
    if (selector == AUDIO_FU_CTRL_MUTE && length == 1 && buffer[0] <= 1) {
        if (entity == UAC2_ENTITY_SPK_FEATURE_UNIT)
            control->speaker_mute = buffer[0];
        else if (entity == UAC2_ENTITY_MIC_FEATURE_UNIT)
            control->microphone_mute = buffer[0];
        else
            return false;
        return true;
    }
    if (entity == UAC2_ENTITY_SPK_FEATURE_UNIT && selector == AUDIO_FU_CTRL_VOLUME && length == 2) {
        const int16_t value = (int16_t)((uint16_t)buffer[0] | (uint16_t)buffer[1] << 8);
        if (value < USBX_AUDIO_VOLUME_MIN_DB * 256 || value > 0)
            return false;
        control->speaker_db = value;
        return true;
    }
    return false;
}

static bool rate_request(const tusb_control_request_t *request, uint8_t speaker, uint8_t microphone)
{
    if (!request)
        return false;
    uint16_t index = tu_le16toh(request->wIndex);
    return request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
           request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT &&
           (index == speaker || index == microphone) && tu_le16toh(request->wLength) == 3 &&
           tu_le16toh(request->wValue) == (AUDIO10_EP_CTRL_SAMPLING_FREQ << 8);
}

bool usbx_audio_rate_get(uint8_t rhport, const tusb_control_request_t *request,
                         uint8_t speaker_endpoint, uint8_t microphone_endpoint)
{
    if (!rate_request(request, speaker_endpoint, microphone_endpoint) ||
        request->bmRequestType_bit.direction != TUSB_DIR_IN || request->bRequest != AUDIO10_CS_REQ_GET_CUR)
        return false;
    uint8_t rate[3] = {U24_TO_U8S_LE(UAC_SAMPLE_RATE)};
    return tud_audio_buffer_and_schedule_control_xfer(rhport, request, rate, sizeof(rate));
}

bool usbx_audio_rate_set(const tusb_control_request_t *request, const uint8_t *buffer,
                         uint8_t speaker_endpoint, uint8_t microphone_endpoint)
{
    if (!buffer || !rate_request(request, speaker_endpoint, microphone_endpoint) ||
        request->bmRequestType_bit.direction != TUSB_DIR_OUT || request->bRequest != AUDIO10_CS_REQ_SET_CUR)
        return false;
    uint32_t rate = buffer[0] | (uint32_t)buffer[1] << 8 | (uint32_t)buffer[2] << 16;
    return rate == UAC_SAMPLE_RATE;
}
