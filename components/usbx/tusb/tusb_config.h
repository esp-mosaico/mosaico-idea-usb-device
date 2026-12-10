// SPDX-License-Identifier: Apache-2.0
// TinyUSB configuration for PORT. Every class any mode uses is compiled in;
// the active descriptor set decides which drivers open (usbd only opens the
// drivers whose interfaces appear in the current configuration).
#pragma once

#include "sdkconfig.h"
#include "usbx_uac_desc.h"
#include "usbx_uvc_desc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ESP32-S31: one OTG controller, UTMI High-Speed PHY on root port 0. */
#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE | OPT_MODE_HIGH_SPEED)
#define BOARD_TUD_RHPORT 0

#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif
#define CFG_TUSB_OS OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH freertos/
#ifndef ESP_PLATFORM
#define ESP_PLATFORM 1
#endif
#define CFG_TUSB_DEBUG 0
#define CFG_TUD_ENABLED 1
#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN __attribute__((aligned(4)))
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_TASK_QUEUE_SZ 64
/* tud_task otherwise returns only after 5 ms without an event, so on a busy
 * bus the usbx polls (NCM refill, touch reports, audio) would never run. */
#define CFG_TUD_TASK_EVENTS_PER_RUN 8

/* INPUT (keyboard + mouse + media keys) */
#define CFG_TUD_HID 1
#define CFG_TUD_HID_EP_BUFSIZE 64

/* STORAGE: one removable writable FAT volume, 512-byte logical sectors. */
#define CFG_TUD_MSC 1
#define CFG_TUD_MSC_EP_BUFSIZE 4096

/* AUDIO is UAC1; DISPLAY retains UAC2. The active descriptors select the class version. */
#define CFG_TUD_AUDIO 1
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP 1
#define CFG_TUD_AUDIO_FUNC_1_DESC_LEN UAC_DEVICE_DESC_LEN_MAX
#define CFG_TUD_AUDIO_FUNC_1_N_FORMATS 1
#define CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE UAC_SAMPLE_RATE
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX UAC_MIC_CHANNELS
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX UAC_SPK_CHANNELS
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_TX UAC_BYTES_PER_SAMPLE
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_RESOLUTION_TX (UAC_BYTES_PER_SAMPLE * 8)
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_N_BYTES_PER_SAMPLE_RX UAC_BYTES_PER_SAMPLE
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_RESOLUTION_RX (UAC_BYTES_PER_SAMPLE * 8)
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_FRAME_SZ_TX (UAC_BYTES_PER_SAMPLE * UAC_MIC_CHANNELS)
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_FRAME_SZ_RX (UAC_BYTES_PER_SAMPLE * UAC_SPK_CHANNELS)
#define CFG_TUD_AUDIO_ENABLE_EP_IN 1
/* AUDIO defaults to 196 B/1 ms maximum; DISPLAY remains 28 B/125 us.
 * Active descriptors select the runtime size, including explicit legacy B1. */
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_EP_SZ_IN UAC_EP_SZ_IN_MAX
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ (UAC_MIC_MS_SZ * UAC_FIFO_MS)
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX UAC_EP_SZ_IN_MAX
#define CFG_TUD_AUDIO_ENABLE_EP_OUT 1
#define CFG_TUD_AUDIO_FUNC_1_FORMAT_1_EP_SZ_OUT UAC_EP_SZ_OUT_MAX
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ (UAC_SPK_MS_SZ * UAC_FIFO_MS)
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX UAC_EP_SZ_OUT_MAX
#define CFG_TUD_AUDIO_FUNC_1_N_AS_INT 2
#define CFG_TUD_AUDIO_FUNC_1_CTRL_BUF_SZ 64

/* DISPLAY (udisp vendor bulk). Unbuffered, and each OUT transfer asks for
 * 8 KB: a transfer ends at 8 KB or at the host's short packet, so the USB task
 * handles ~1.7k callbacks/s at 30 fps instead of one per 512-byte packet. */
#define CFG_TUD_VENDOR 1
#define CFG_TUD_VENDOR_RX_BUFSIZE 0
#define CFG_TUD_VENDOR_TX_BUFSIZE 0
#define CFG_TUD_VENDOR_RX_NEED_ZLP 1
#define CFG_TUD_VENDOR_RX_EPSIZE 8192
#define CFG_TUD_VENDOR_TX_EPSIZE 512

/* CAMERA: two UVC functions, one streaming interface each. A bulk payload is
 * up to 4 packets under one 2-byte header, so a ~40 KB JPEG is ~20 transfers. */
#define CFG_TUD_VIDEO 2
#define CFG_TUD_VIDEO_STREAMING 2
#define CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE 2048

/* NETWORK (CDC-NCM). The buffers are static internal RAM in every mode: two
 * IN blocks let Wi-Fi frames gather while the PC reads the previous one. */
#define CFG_TUD_NCM 1
#define CFG_TUD_NCM_IN_NTB_N 2
#define CFG_TUD_NCM_OUT_NTB_N 1

#ifdef __cplusplus
}
#endif
