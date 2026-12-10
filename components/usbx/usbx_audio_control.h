// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "tusb.h"

enum { USBX_AUDIO_VOLUME_MIN_DB = -50 };
typedef struct {
    uint8_t speaker_mute, microphone_mute;
    int16_t speaker_db;
} usbx_audio_control_t;

bool usbx_audio_control_get(uint8_t rhport, const tusb_control_request_t *request,
                            const usbx_audio_control_t *control, uint8_t interface);
bool usbx_audio_control_set(const tusb_control_request_t *request, const uint8_t *buffer,
                            usbx_audio_control_t *control, uint8_t interface);
/* DISPLAY retains UAC2 clock/entity requests; AUDIO uses UAC1 entities/endpoints. */
bool usbx_audio2_control_get(uint8_t rhport, const tusb_control_request_t *request,
                             const usbx_audio_control_t *control, uint8_t interface);
bool usbx_audio2_control_set(const tusb_control_request_t *request, const uint8_t *buffer,
                             usbx_audio_control_t *control, uint8_t interface);
bool usbx_audio_rate_get(uint8_t rhport, const tusb_control_request_t *request,
                         uint8_t speaker_endpoint, uint8_t microphone_endpoint);
bool usbx_audio_rate_set(const tusb_control_request_t *request, const uint8_t *buffer,
                         uint8_t speaker_endpoint, uint8_t microphone_endpoint);
