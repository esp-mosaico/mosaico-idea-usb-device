// SPDX-License-Identifier: Apache-2.0
// Exercise the pinned TinyUSB probe controls and private payload builder.
// Full-size bulk payloads are legal: receivers must retain the negotiated limit
// instead of assuming that every payload ends with a USB short packet.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usbx_priv.h"

// ESP32-S31 uses a 32-bit uint_fast16_t (enforced by usbx_video.c). Darwin
// uses 16 bits, which would truncate large frame remainders in this host-only
// compilation of the same packetizer. Match the target ABI for this unit.
#if UINT_FAST16_MAX < UINT32_MAX
#define uint_fast16_t uint_fast32_t
#endif
#ifndef USBX_VIDEO_SOURCE
#define USBX_VIDEO_SOURCE "class/video/video_device.c"
#endif
#include USBX_VIDEO_SOURCE

static unsigned checks;
#define CHECK(condition)                                                                                        \
    do {                                                                                                       \
        ++checks;                                                                                              \
        if (!(condition)) {                                                                                    \
            fprintf(stderr, "FAIL %d: %s\n", __LINE__, #condition);                                             \
            abort();                                                                                           \
        }                                                                                                      \
    } while (0)

static video_probe_and_commit_control_t control_payload;
tusb_speed_t tud_speed_get(void) { return TUSB_SPEED_HIGH; }

int esp_read_mac(uint8_t *p, int type)
{
    (void)type;
    memcpy(p, "123456", 6);
    return 0;
}

const char *usbx_net_mac_string(void)
{
    return "313233343536";
}

bool usbd_edpt_open(uint8_t rhport, const tusb_desc_endpoint_t *ep)
{
    CHECK(rhport == 0 && ep->bmAttributes.xfer == TUSB_XFER_BULK);
    return true;
}

void usbd_edpt_close(uint8_t rhport, uint8_t ep)
{
    (void)rhport;
    (void)ep;
}

bool usbd_edpt_iso_alloc(uint8_t rhport, uint8_t ep, uint16_t packet_size)
{
    (void)rhport;
    (void)ep;
    (void)packet_size;
    CHECK(!"bulk camera must not allocate an ISO endpoint");
    return false;
}

bool usbd_edpt_iso_activate(uint8_t rhport, const tusb_desc_endpoint_t *ep)
{
    (void)rhport;
    (void)ep;
    CHECK(!"bulk camera must not activate an ISO endpoint");
    return false;
}

bool tud_control_status(uint8_t rhport, const tusb_control_request_t *request)
{
    CHECK(rhport == 0 && request->wLength == 0);
    return true;
}

bool tud_control_xfer(uint8_t rhport, const tusb_control_request_t *request, void *buffer, uint16_t len)
{
    CHECK(rhport == 0 && request->wLength == sizeof(control_payload) && len == sizeof(control_payload));
    if (request->bmRequestType_bit.direction == TUSB_DIR_IN)
        memcpy(&control_payload, buffer, len);
    else
        memcpy(buffer, &control_payload, len);
    return true;
}

static video_probe_and_commit_control_t get_probe(uint8_t itf)
{
    const tusb_control_request_t request = {
        .bmRequestType = 0xa1, .bRequest = VIDEO_REQUEST_GET_CUR,
        .wValue = VIDEO_VS_CTL_PROBE << 8, .wIndex = itf, .wLength = sizeof(control_payload),
    };
    memset(&control_payload, 0xa5, sizeof(control_payload));
    CHECK(videod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &request));
    return control_payload;
}

static void set_control(uint8_t itf, uint8_t selector, video_probe_and_commit_control_t value)
{
    const tusb_control_request_t request = {
        .bmRequestType = 0x21, .bRequest = VIDEO_REQUEST_SET_CUR,
        .wValue = selector << 8, .wIndex = itf, .wLength = sizeof(control_payload),
    };
    control_payload = value;
    CHECK(videod_control_xfer_cb(0, CONTROL_STAGE_SETUP, &request));
    CHECK(videod_control_xfer_cb(0, CONTROL_STAGE_DATA, &request));
}

static void probe_defaults(usbx_camera_caps_t caps)
{
    g_usbx_desc_mode = USBX_CAMERA;
    usbx_desc_camera_caps(&caps);
    videod_reset(0);
    const uint8_t *config = tud_descriptor_configuration_cb(0);
    const uint8_t *end = config + tu_unaligned_read16(config + 2);
    const uint8_t *cur = config + TUD_CONFIG_DESC_LEN;
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(tu_desc_type(cur) == TUSB_DESC_INTERFACE_ASSOCIATION);
        cur = tu_desc_next(cur);
        uint16_t opened = videod_open(0, (const tusb_desc_interface_t *)cur, (uint16_t)(end - cur));
        CHECK(opened > 0);
        cur += opened;
    }
    CHECK(cur == end);

    video_probe_and_commit_control_t sign = get_probe(USBX_CAM_ITF_VS1);
    CHECK(sign.bFormatIndex == 1 && sign.bFrameIndex == 1);
    CHECK(sign.dwFrameInterval == UVC_INTERVAL_100NS && sign.dwMaxVideoFrameSize == UVC_MAX_FRAME);
    CHECK(sign.dwMaxPayloadTransferSize == CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE);
    set_control(USBX_CAM_ITF_VS1, VIDEO_VS_CTL_COMMIT, sign);
    CHECK(_videod_streaming_itf[0].state == VS_STATE_COMMITTED);

    video_probe_and_commit_control_t live = get_probe(USBX_CAM_ITF_VS2);
    CHECK(live.bFormatIndex == 1 && live.bFrameIndex == (caps.sensor ? 2 : 1));
    CHECK(live.dwFrameInterval == (caps.sensor == USBX_CAMERA_SENSOR_SC101IOT
                                      ? UVC_SC_VGA_INTERVAL_100NS : UVC_INTERVAL_100NS));
    CHECK(live.dwMaxVideoFrameSize == UVC_MAX_FRAME);
    CHECK(live.dwMaxPayloadTransferSize == CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE);
    CHECK(_videod_streaming_itf[0].state == VS_STATE_COMMITTED);
    CHECK(!memcmp(&_videod_streaming_itf[0].probe_commit_payload, &sign, sizeof(sign)));

    if (caps.sensor) {
        video_probe_and_commit_control_t native = {
            .bFormatIndex = 1, .bFrameIndex = 1, .dwFrameInterval = caps.interval_100ns,
        };
        set_control(USBX_CAM_ITF_VS2, VIDEO_VS_CTL_PROBE, native);
        live = get_probe(USBX_CAM_ITF_VS2);
        CHECK(live.bFrameIndex == 1 && live.dwFrameInterval == caps.interval_100ns);
        CHECK(live.dwMaxVideoFrameSize == (uint32_t)caps.width * caps.height * 2);
        CHECK(live.dwMaxPayloadTransferSize == CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE);
    }
    set_control(USBX_CAM_ITF_VS2, VIDEO_VS_CTL_COMMIT, live);
    CHECK(_videod_streaming_itf[1].state == VS_STATE_COMMITTED);
    CHECK(!memcmp(&_videod_streaming_itf[0].probe_commit_payload, &sign, sizeof(sign)));
}

static void frame(size_t size, uint32_t limit)
{
    uint8_t *source = malloc(size), *received = malloc(size);
    CHECK(source && received);
    for (size_t i = 0; i < size; ++i) {
        source[i] = (uint8_t)(i * 17 + i / 255);
    }
    // Entropy bytes can resemble a UVC header. A receiver must never scan them
    // heuristically to infer a boundary which negotiation already supplies.
    for (size_t i = 64; i + 2 < size; i += 511) {
        source[i] = 2;
        source[i + 1] = 0x82;
    }
    videod_streaming_interface_t stream = {
        .buffer = source,
        .bufsize = (uint32_t)size,
        .max_payload_transfer_size = limit,
    };
    uint8_t packet[CFG_TUD_VIDEO_STREAMING_EP_BUFSIZE] = {2, 0x81};
    size_t received_size = 0, payloads = 0, full_payloads = 0;
    while (stream.offset < stream.bufsize) {
        size_t length = _prepare_in_payload(&stream, packet);
        CHECK(length >= 2 && length <= limit);
        CHECK(packet[0] == 2 && (packet[1] & 0x81) == 0x81);
        CHECK(!!(packet[1] & 2) == (stream.offset == stream.bufsize));
        CHECK(length - 2 <= size - received_size);
        memcpy(received + received_size, packet + 2, length - 2);
        received_size += length - 2;
        ++payloads;
        full_payloads += length == limit;
    }
    CHECK(received_size == size && !memcmp(source, received, size));
    CHECK(payloads == (size + limit - 3) / (limit - 2));
    if (size >= limit - 2) {
        CHECK(full_payloads > 0);
    }
    // A final payload may carry both EOF and image bytes, including when it
    // fills the negotiated limit exactly. There is no separate EOF-only packet.
    CHECK(packet[1] & 2);
    free(received);
    free(source);
}

int main(void)
{
    probe_defaults((usbx_camera_caps_t){USBX_CAMERA_SENSOR_SC101IOT, 1280, 720, 666666, 1024 * 1024});
    probe_defaults((usbx_camera_caps_t){USBX_CAMERA_SENSOR_OV3640, 2048, 1536, 666666, 1024 * 1024});
    probe_defaults((usbx_camera_caps_t){0});
    const size_t sizes[] = {1, 510, 511, 512, 2046, 2047, 4092, 4093, 30000, 200000};
    const uint32_t limits[] = {511, 512, 1024, 2047, 2048};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        for (size_t j = 0; j < sizeof(limits) / sizeof(limits[0]); ++j) {
            frame(sizes[i], limits[j]);
        }
    }
    printf("PASS pinned TinyUSB probe defaults, stream isolation and bulk payload boundaries: %u checks\n", checks);
    return 0;
}
