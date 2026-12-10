// SPDX-License-Identifier: Apache-2.0
// UVC1.5 MJPEG over HS bulk. VGA is the default; native remains selectable.
#pragma once
#define UVC_W 640
#define UVC_H 480
#define UVC_FPS 30
#define UVC_EP_SIZE 512
#define UVC_INTERVAL_100NS (10000000 / UVC_FPS)
#define UVC_SC_VGA_INTERVAL_100NS 400000u
#define UVC_MAX_FRAME (UVC_W * UVC_H * 2)
#define UVC_CLOCK_HZ 27000000
#define UVC_ENTITY_CAMERA 0x01
#define UVC_ENTITY_OUTPUT 0x02
#define UVC_CAMERA_DESC_LEN_N(n)                                                                               \
    (TUD_VIDEO_DESC_IAD_LEN + TUD_VIDEO_DESC_STD_VC_LEN + TUD_VIDEO_DESC_CS_VC_LEN + 1 +                       \
     TUD_VIDEO_DESC_CAMERA_TERM_LEN + TUD_VIDEO_DESC_OUTPUT_TERM_LEN + TUD_VIDEO_DESC_STD_VS_LEN +             \
     TUD_VIDEO_DESC_CS_VS_IN_LEN + 1 + TUD_VIDEO_DESC_CS_VS_FMT_MJPEG_LEN +                                    \
     (n) * TUD_VIDEO_DESC_CS_VS_FRM_MJPEG_CONT_LEN + TUD_VIDEO_DESC_CS_VS_COLOR_MATCHING_LEN + 7)
#define UVC_CAMERA_DESC_LEN UVC_CAMERA_DESC_LEN_N(1)
#define UVC_CAMERA_HEADER(str, itf, ep, n, default_frame)                                                      \
    TUD_VIDEO_DESC_IAD(itf, 2, str), TUD_VIDEO_DESC_STD_VC(itf, 0, str),                                       \
        TUD_VIDEO_DESC_CS_VC(0x0150, TUD_VIDEO_DESC_CAMERA_TERM_LEN + TUD_VIDEO_DESC_OUTPUT_TERM_LEN,          \
                             UVC_CLOCK_HZ, (itf) + 1),                                                         \
        TUD_VIDEO_DESC_CAMERA_TERM(UVC_ENTITY_CAMERA, 0, 0, 0, 0, 0, 0),                                       \
        TUD_VIDEO_DESC_OUTPUT_TERM(UVC_ENTITY_OUTPUT, VIDEO_TT_STREAMING, 0, UVC_ENTITY_CAMERA, 0),            \
        TUD_VIDEO_DESC_STD_VS((itf) + 1, 0, 1, str),                                                           \
        TUD_VIDEO_DESC_CS_VS_INPUT(1,                                                                          \
                                   TUD_VIDEO_DESC_CS_VS_FMT_MJPEG_LEN +                                        \
                                       (n) * TUD_VIDEO_DESC_CS_VS_FRM_MJPEG_CONT_LEN +                         \
                                       TUD_VIDEO_DESC_CS_VS_COLOR_MATCHING_LEN,                                \
                                   ep, 0, UVC_ENTITY_OUTPUT, 0, 0, 0, 0),                                      \
        TUD_VIDEO_DESC_CS_VS_FMT_MJPEG(1, n, 0, default_frame, 0, 0, 0, 0)
/* A conservative YUV422 bound matches the pinned TinyUSB PROBE calculation;
 * the producer's independent compressed capacity is validated at offer time. */
#define UVC_CAMERA_FRAME(index, w, h, interval)                                                                \
    TUD_VIDEO_DESC_CS_VS_FRM_MJPEG_CONT(index, 0, w, h, (w) * (h) * 16u,                                       \
                                        (w) * (h) * 16u * ((10000000u + (interval) - 1u) / (interval)),        \
                                        (w) * (h) * 2u, interval, interval, interval, interval)
#define UVC_CAMERA_TAIL(ep)                                                                                    \
    TUD_VIDEO_DESC_CS_VS_COLOR_MATCHING(VIDEO_COLOR_PRIMARIES_BT709, VIDEO_COLOR_XFER_CH_BT709,                \
                                        VIDEO_COLOR_COEF_SMPTE170M),                                           \
        TUD_VIDEO_DESC_EP_BULK(ep, UVC_EP_SIZE, 1)
#define UVC_CAMERA_DESCRIPTOR(str, itf, ep)                                                                    \
    UVC_CAMERA_HEADER(str, itf, ep, 1, 1), UVC_CAMERA_FRAME(1, UVC_W, UVC_H, UVC_INTERVAL_100NS),              \
        UVC_CAMERA_TAIL(ep)
#define UVC_CAMERA_NATIVE_DESCRIPTOR(str, itf, ep, w, h, interval, vga_interval)                               \
    UVC_CAMERA_HEADER(str, itf, ep, 2, 2), UVC_CAMERA_FRAME(1, w, h, interval),                               \
        UVC_CAMERA_FRAME(2, UVC_W, UVC_H, vga_interval), UVC_CAMERA_TAIL(ep)
