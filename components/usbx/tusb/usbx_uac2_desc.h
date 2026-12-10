// SPDX-License-Identifier: Apache-2.0
// DISPLAY retains the released UAC2 descriptor and Windows IDD binding.
#pragma once

#define UAC2_ENTITY_CLOCK 0x04
#define UAC2_ENTITY_SPK_INPUT_TERMINAL 0x01
#define UAC2_ENTITY_SPK_FEATURE_UNIT 0x02
#define UAC2_ENTITY_SPK_OUTPUT_TERMINAL 0x03
#define UAC2_ENTITY_MIC_INPUT_TERMINAL 0x11
#define UAC2_ENTITY_MIC_FEATURE_UNIT 0x12
#define UAC2_ENTITY_MIC_OUTPUT_TERMINAL 0x13

/* Preserve UAC2's layout while advertising only controls the mono codec and
 * microphone PCM path implement. Per-channel levels and mic gain are absent. */
#define UAC2_SPK_MASTER_CTRL \
    (AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_MUTE_POS | AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_VOLUME_POS)
#define UAC2_MIC_MASTER_CTRL (AUDIO_CTRL_RW << AUDIO_FEATURE_UNIT_CTRL_MUTE_POS)
#define UAC2_FU_LEN (6 + (2 + 1) * 4)
#define UAC2_DESC_FEATURE_UNIT(_unitid, _srcid, _master) \
    UAC2_FU_LEN, TUSB_DESC_CS_INTERFACE, AUDIO_CS_AC_INTERFACE_FEATURE_UNIT, _unitid, _srcid, \
    U32_TO_U8S_LE(_master), U32_TO_U8S_LE(0), U32_TO_U8S_LE(0), 0x00

#define UAC2_CS_AC_TOTAL_LEN                                                                                 \
    (TUD_AUDIO_DESC_CLK_SRC_LEN + UAC2_FU_LEN + TUD_AUDIO_DESC_INPUT_TERM_LEN + TUD_AUDIO_DESC_OUTPUT_TERM_LEN + \
     TUD_AUDIO_DESC_INPUT_TERM_LEN + TUD_AUDIO_DESC_OUTPUT_TERM_LEN + UAC2_FU_LEN)

#define UAC2_AS_ALT1_LEN                                                                                    \
    (TUD_AUDIO_DESC_STD_AS_INT_LEN + TUD_AUDIO_DESC_CS_AS_INT_LEN + TUD_AUDIO_DESC_TYPE_I_FORMAT_LEN +     \
     TUD_AUDIO_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO_DESC_CS_AS_ISO_EP_LEN)

#define UAC2_DEVICE_DESC_LEN                                                                          \
    (TUD_AUDIO_DESC_IAD_LEN + TUD_AUDIO_DESC_STD_AC_LEN + TUD_AUDIO_DESC_CS_AC_LEN + UAC2_CS_AC_TOTAL_LEN + \
     TUD_AUDIO_DESC_STD_AS_INT_LEN + UAC2_AS_ALT1_LEN + TUD_AUDIO_DESC_STD_AS_ISO_FB_EP_LEN +              \
     TUD_AUDIO_DESC_STD_AS_INT_LEN + UAC2_AS_ALT1_LEN)

/* Interfaces: _itf = control, _itf+1 = speaker stream, _itf+2 = mic stream. */
#define UAC2_HEADSET_DESCRIPTOR(_itf, _stridx, _epout, _epin, _epfb)                                         \
    TUD_AUDIO_DESC_IAD(_itf, 3, 0x00),                                                                       \
    TUD_AUDIO_DESC_STD_AC(_itf, 0x00, _stridx),                                                              \
    TUD_AUDIO_DESC_CS_AC(0x0200, AUDIO_FUNC_HEADSET, UAC2_CS_AC_TOTAL_LEN, AUDIO_CS_AS_INTERFACE_CTRL_LATENCY_POS), \
    TUD_AUDIO_DESC_CLK_SRC(UAC2_ENTITY_CLOCK, 3, 7, 0x00, 0x00),                                             \
    TUD_AUDIO_DESC_INPUT_TERM(UAC2_ENTITY_SPK_INPUT_TERMINAL, AUDIO_TERM_TYPE_USB_STREAMING, 0x00,           \
                              UAC2_ENTITY_CLOCK, UAC_SPK_CHANNELS, AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00, \
                              (AUDIO_CTRL_R << AUDIO_IN_TERM_CTRL_CONNECTOR_POS), 0x00),                     \
    UAC2_DESC_FEATURE_UNIT(UAC2_ENTITY_SPK_FEATURE_UNIT, UAC2_ENTITY_SPK_INPUT_TERMINAL, UAC2_SPK_MASTER_CTRL), \
    TUD_AUDIO_DESC_OUTPUT_TERM(UAC2_ENTITY_SPK_OUTPUT_TERMINAL, AUDIO_TERM_TYPE_OUT_GENERIC_SPEAKER, 0x00,   \
                               UAC2_ENTITY_SPK_FEATURE_UNIT, UAC2_ENTITY_CLOCK, 0x0000, 0x00),               \
    TUD_AUDIO_DESC_INPUT_TERM(UAC2_ENTITY_MIC_INPUT_TERMINAL, AUDIO_TERM_TYPE_IN_GENERIC_MIC,                \
                              UAC2_ENTITY_MIC_OUTPUT_TERMINAL, UAC2_ENTITY_CLOCK, UAC_MIC_CHANNELS,          \
                              AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00,                                     \
                              (AUDIO_CTRL_R << AUDIO_IN_TERM_CTRL_CONNECTOR_POS), 0x00),                     \
    TUD_AUDIO_DESC_OUTPUT_TERM(UAC2_ENTITY_MIC_OUTPUT_TERMINAL, AUDIO_TERM_TYPE_USB_STREAMING, 0x00,         \
                               UAC2_ENTITY_MIC_FEATURE_UNIT, UAC2_ENTITY_CLOCK, 0x0000, 0x00),               \
    UAC2_DESC_FEATURE_UNIT(UAC2_ENTITY_MIC_FEATURE_UNIT, UAC2_ENTITY_MIC_INPUT_TERMINAL, UAC2_MIC_MASTER_CTRL), \
    /* speaker stream: alt 0 idle, alt 1 streaming with async feedback */                                   \
    TUD_AUDIO_DESC_STD_AS_INT(_itf + 1, 0x00, 0x00, _stridx + 1),                                            \
    TUD_AUDIO_DESC_STD_AS_INT(_itf + 1, 0x01, 0x02, _stridx + 1),                                            \
    TUD_AUDIO_DESC_CS_AS_INT(UAC2_ENTITY_SPK_INPUT_TERMINAL, AUDIO_CTRL_NONE, AUDIO_FORMAT_TYPE_I,           \
                             AUDIO_DATA_FORMAT_TYPE_I_PCM, UAC_SPK_CHANNELS,                                 \
                             AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00),                                     \
    TUD_AUDIO_DESC_TYPE_I_FORMAT(UAC_BYTES_PER_SAMPLE, UAC_BYTES_PER_SAMPLE * 8),                            \
    TUD_AUDIO_DESC_STD_AS_ISO_EP(_epout, (TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS | TUSB_ISO_EP_ATT_DATA), \
                                 UAC_EP_SZ_OUT, UAC_HS_STREAM_INTERVAL),                                     \
    TUD_AUDIO_DESC_CS_AS_ISO_EP(AUDIO_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, AUDIO_CTRL_NONE,             \
                                AUDIO_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_MILLISEC, 0x0001),                   \
    TUD_AUDIO_DESC_STD_AS_ISO_FB_EP(_epfb, 4, UAC_HS_INTERVAL),                                              \
    /* microphone stream */                                                                                 \
    TUD_AUDIO_DESC_STD_AS_INT(_itf + 2, 0x00, 0x00, _stridx + 2),                                            \
    TUD_AUDIO_DESC_STD_AS_INT(_itf + 2, 0x01, 0x01, _stridx + 2),                                            \
    TUD_AUDIO_DESC_CS_AS_INT(UAC2_ENTITY_MIC_OUTPUT_TERMINAL, AUDIO_CTRL_NONE, AUDIO_FORMAT_TYPE_I,          \
                             AUDIO_DATA_FORMAT_TYPE_I_PCM, UAC_MIC_CHANNELS,                                 \
                             AUDIO_CHANNEL_CONFIG_NON_PREDEFINED, 0x00),                                     \
    TUD_AUDIO_DESC_TYPE_I_FORMAT(UAC_BYTES_PER_SAMPLE, UAC_BYTES_PER_SAMPLE * 8),                            \
    TUD_AUDIO_DESC_STD_AS_ISO_EP(_epin, (TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS | TUSB_ISO_EP_ATT_DATA), \
                                 UAC_EP_SZ_IN, UAC_HS_STREAM_INTERVAL),                                      \
    TUD_AUDIO_DESC_CS_AS_ISO_EP(AUDIO_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, AUDIO_CTRL_NONE,             \
                                AUDIO_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0x0000)
