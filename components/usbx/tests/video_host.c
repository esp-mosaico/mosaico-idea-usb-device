// SPDX-License-Identifier: Apache-2.0
// Real descriptors/commit/ownership code, with USB endpoint and clock spies.
#include "device/usbd_pvt.h"
#include "usbx_priv.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
static int checks;
#define CHECK(x)                                                                                               \
    do {                                                                                                       \
        checks++;                                                                                              \
        if (!(x)) {                                                                                            \
            fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x);                                                    \
            abort();                                                                                           \
        }                                                                                                      \
    } while (0)
static int64_t now = 1000000;
tusb_speed_t tud_speed_get(void) { return TUSB_SPEED_HIGH; }
static size_t wire[2];
static unsigned starts[2], returns[16];
static const uint8_t *loans[16];
static usbx_camera_caps_t probe;
static esp_err_t probe_result;
static bool fail_xfer;
int64_t esp_timer_get_time(void)
{
    return now;
}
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
void usbd_edpt_stall(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
}
void usbd_edpt_clear_stall(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
}
bool usbd_edpt_release(uint8_t p, uint8_t ep)
{
    (void)p;
    (void)ep;
    return true;
}
bool tud_suspended(void) { return false; }
bool tud_video_n_streaming(uint_fast8_t c, uint_fast8_t s)
{
    (void)c;
    (void)s;
    return true;
}
bool tud_video_n_frame_xfer(uint_fast8_t c, uint_fast8_t s, void *p, size_t n)
{
    CHECK(c < 2 && s == 0 && p == NULL);
    if (fail_xfer)
        return false;
    wire[c] = n;
    starts[c]++;
    /* The pinned tud_video_n_frame_xfer prepares offset zero synchronously,
     * before usbd_edpt_xfer queues anything for the host to read. */
    uint8_t initial[2048];
    memset(initial, 0xa5, sizeof(initial));
    size_t first = n < 2046 ? n : 2046;
    tud_video_payload_request_t r = {initial + 1, first, 0};
    tud_video_prepare_payload_cb(c, s, &r);
    CHECK(initial[0] == 0xa5 && initial[first + 1] == 0xa5);
    return true;
}
static void done(int cam, uint8_t *p, void *ctx)
{
    (void)ctx;
    CHECK(cam >= 0 && cam < 2);
    for (int i = 0; i < 16; i++)
        if (loans[i] == p) {
            returns[i]++;
            return;
        }
    CHECK(!"unknown returned pointer");
}
static esp_err_t prepare(void *ctx, usbx_camera_caps_t *out)
{
    (void)ctx;
    *out = probe;
    return probe_result;
}
static uint16_t le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}
static void descriptors(int sensor)
{
    const uint8_t *p = tud_descriptor_configuration_cb(0);
    size_t len = le16(p + 2), off = 0;
    int stream = -1, n[2] = {0};
    while (off < len) {
        CHECK(p[off] >= 2 && off + p[off] <= len);
        const uint8_t *d = p + off;
        if (d[1] == TUSB_DESC_INTERFACE && d[5] == TUSB_CLASS_VIDEO && d[6] == VIDEO_SUBCLASS_STREAMING)
            stream = d[2] == 1 ? 1 : 0;
        if (d[1] == TUSB_DESC_CS_INTERFACE && stream >= 0 && d[2] == VIDEO_CS_ITF_VS_FORMAT_MJPEG) {
            CHECK(d[3] == 1 && d[6] == (stream == 0 && sensor ? 2 : 1));
            CHECK(d[4] == (stream == 0 && sensor ? 2 : 1));
        }
        if (d[1] == TUSB_DESC_CS_INTERFACE && stream >= 0 && d[2] == VIDEO_CS_ITF_VS_FRAME_MJPEG) {
            int index = ++n[stream];
            CHECK(d[3] == index);
            uint16_t w = le16(d + 5), h = le16(d + 7);
            CHECK(w == (stream == 0 && sensor && index == 1 ? (sensor == 1 ? 2048 : 1280) : 640));
            CHECK(h == (stream == 0 && sensor && index == 1 ? (sensor == 1 ? 1536 : 720) : 480));
            uint32_t interval = d[21] | (uint32_t)d[22] << 8 | (uint32_t)d[23] << 16 | (uint32_t)d[24] << 24;
            CHECK(interval == (stream == 0 && sensor && index == 1 ? 666666u :
                               stream == 0 && sensor == 2 ? UVC_SC_VGA_INTERVAL_100NS : UVC_INTERVAL_100NS));
        }
        off += d[0];
    }
    CHECK(off == len && n[1] == 1 && n[0] == (sensor ? 2 : 1));
    const tusb_desc_device_t *dev = (const void *)tud_descriptor_device_cb();
    CHECK(dev->idVendor == 0x303a && dev->idProduct == 0x82a2);
}
static usbx_camera_request_t request(int cam)
{
    usbx_camera_request_t r;
    CHECK(usbx_camera_get_request(cam, &r));
    return r;
}
static void commit(int ctl, int frame, uint32_t interval)
{
    video_probe_and_commit_control_t p = {
        .bFormatIndex = 1, .bFrameIndex = frame, .dwFrameInterval = interval, .dwMaxPayloadTransferSize = 2048};
    CHECK(tud_video_commit_cb(ctl, 0, &p) == VIDEO_ERROR_NONE);
}
static void chunk(int ctl, size_t offset, size_t len, const uint8_t *expected, size_t source_size)
{
    uint8_t out[2050];
    memset(out, 0xa5, sizeof(out));
    CHECK(len <= 2048);
    tud_video_payload_request_t r = {out + 1, len, offset};
    tud_video_prepare_payload_cb(ctl, 0, &r);
    CHECK(out[0] == 0xa5 && out[len + 1] == 0xa5);
    for (size_t i = 0; i < len; i++)
        CHECK(out[i + 1] == (expected && offset + i < source_size ? expected[offset + i] : 0));
}
static void finish(int ctl, const uint8_t *expected, size_t size)
{
    for (size_t o = 0; o < wire[ctl];) {
        size_t n = wire[ctl] - o;
        if (n > 2046)
            n = 2046;
        chunk(ctl, o, n, expected, size);
        o += n;
    }
    tud_video_frame_xfer_complete_cb(ctl, 0);
}
int main(void)
{
    g_usbx_desc_mode = USBX_CAMERA;
    usbx_desc_init();
    usbx_camera_set_done(done, NULL);
    usbx_camera_set_prepare(prepare, NULL);
    probe = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_OV3640, 2048, 1536, 666666, 1024 * 1024};
    usbx_video_reset();
    usbx_video_prepare();
    descriptors(1);
    usbx_camera_request_t r = request(0);
    CHECK(r.width == 640 && r.height == 480 && r.frame_index == 2 && !r.committed && r.commit_id == 0);
    commit(1, 1, 666666);
    r = request(0);
    CHECK(r.width == 2048 && r.height == 1536 && r.committed && r.commit_id == 1);
    video_probe_and_commit_control_t bad = {
        .bFormatIndex = 1, .bFrameIndex = 3, .dwMaxPayloadTransferSize = 2048};
    CHECK(tud_video_commit_cb(1, 0, &bad) == VIDEO_ERROR_OUT_OF_RANGE);
    CHECK(request(0).generation == r.generation);
    CHECK(request(0).commit_id == r.commit_id);
    CHECK(tud_video_commit_cb(0, 0, &bad) == VIDEO_ERROR_OUT_OF_RANGE);
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t *map = mmap(NULL, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(map != MAP_FAILED);
    uint8_t *rom = map + page - 510;
    memset(rom, 0x5a, 510);
    CHECK(!mprotect(map, page, PROT_READ) && !mprotect(map + page, page, PROT_NONE));
    loans[0] = rom;
    CHECK(usbx_camera_offer_frame(0, rom, 510, 510, r.generation));
    now += 1100000;
    CHECK(!usbx_camera_streaming(0));
    usbx_video_poll();
    CHECK(wire[1] == 511);
    CHECK(!usbx_camera_streaming(0) && "initial payload queue must not count as host activity");
    finish(1, rom, 510);
    CHECK(usbx_camera_streaming(0)); /* One-payload frames renew only on completion. */
    CHECK(returns[0] == 0);
    uint8_t *a = malloc(200000), *b = malloc(180000), *c = malloc(1024);
    CHECK(a && b && c);
    memset(a, 0x37, 200000);
    memset(b, 0x9a, 180000);
    memset(c, 0x16, 1024);
    loans[1] = a;
    loans[2] = b;
    loans[3] = c;
    CHECK(usbx_camera_offer_frame(0, a, 200000, 200000, r.generation));
    CHECK(returns[0] == 1);
    now += 100000;
    usbx_video_poll();
    CHECK(wire[1] >= 200000);
    now += 1100000;
    CHECK(!usbx_camera_streaming(0));
    chunk(1, 0, 2046, a, 200000);
    CHECK(!usbx_camera_streaming(0));
    now += 900000;
    chunk(1, 2046, 2046, a, 200000);
    CHECK(usbx_camera_streaming(0));
    now += 900000;
    chunk(1, 4092, 2046, a, 200000);
    CHECK(usbx_camera_streaming(0));
    CHECK(usbx_camera_offer_frame(0, b, 180000, 180000, r.generation));
    CHECK(returns[1] == 0);
    finish(1, a, 200000);
    CHECK(returns[1] == 1 && returns[2] == 0);
    now += 100000;
    usbx_video_poll();
    CHECK(wire[1] >= 180000);
    usbx_video_reset();
    CHECK(returns[1] == 1 && returns[2] == 1);
    CHECK(request(0).commit_id == r.commit_id);
    chunk(1, 2046, 2046, NULL, 0);
    tud_video_frame_xfer_complete_cb(1, 0);
    usbx_video_reset();
    CHECK(returns[1] == 1 && returns[2] == 1);
    CHECK(!usbx_camera_offer_frame(0, c, 1024, 1024, r.generation));
    CHECK(returns[3] == 1);
    commit(1, 2, UVC_INTERVAL_100NS);
    CHECK(request(0).commit_id == r.commit_id + 1);
    r = request(0);
    CHECK(r.width == 640 && r.height == 480 && r.generation > 1);
    CHECK(usbx_camera_offer_frame(0, a, 510, 510, r.generation));
    CHECK(usbx_camera_offer_frame(0, a, 510, 510, r.generation));
    now += 100000;
    usbx_video_poll();
    usbx_camera_withdraw(0);
    usbx_video_poll();
    CHECK(returns[1] == 2);
    CHECK(request(0).generation != r.generation);
    CHECK(request(0).commit_id == r.commit_id);
    now += 1100000;
    CHECK(!usbx_camera_streaming(0));
    chunk(1, 0, 511, NULL, 0);
    CHECK(!usbx_camera_streaming(0));
    tud_video_frame_xfer_complete_cb(1, 0);
    CHECK(!usbx_camera_streaming(0) && "empty late completion must not count as host activity");
    CHECK(returns[1] == 2);
    r = request(0);
    CHECK(!usbx_camera_offer_frame(0, b, 180000, 179999, r.generation));
    CHECK(returns[2] == 2);
    CHECK(!usbx_camera_offer_frame(0, c, 0, 1024, r.generation));
    CHECK(returns[3] == 2);
    probe = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_SC101IOT, 1280, 720, 666666, 1024 * 1024};
    usbx_video_reset();
    usbx_video_prepare();
    CHECK(request(0).commit_id == r.commit_id);
    descriptors(2);
    CHECK(request(0).width == 640 && request(0).interval_100ns == UVC_SC_VGA_INTERVAL_100NS);
    commit(1, 2, UVC_SC_VGA_INTERVAL_100NS);
    CHECK(request(0).width == 640 && request(0).height == 480);
    commit(1, 1, 666666);
    CHECK(request(0).width == 1280);
    probe.width = 2048;
    probe.height = 1536;
    usbx_video_reset();
    usbx_video_prepare();
    descriptors(0);
    CHECK(request(0).width == 640);
    probe_result = ESP_FAIL;
    usbx_video_prepare();
    descriptors(0);
    commit(0, 1, UVC_INTERVAL_100NS);
    r = request(1);
    CHECK(r.width == 640 && r.height == 480);
    loans[4] = a + 1024;
    usbx_camera_offer(1, (uint8_t *)loans[4], 1000);
    now += 100000;
    usbx_video_poll();
    finish(0, loans[4], 1000);
    usbx_video_reset();
    CHECK(returns[4] == 0);
    commit(0, 1, UVC_INTERVAL_100NS);
    now += 100000;
    usbx_video_poll();
    finish(0, loans[4], 1000);
    CHECK(returns[4] == 0);
    usbx_camera_withdraw(1);
    usbx_video_poll();
    CHECK(returns[4] == 1);
    free(a);
    free(b);
    free(c);
    munmap(map, page * 2);
    printf("PASS %d production descriptor/commit/payload/loan checks\n", checks);
    return 0;
}
