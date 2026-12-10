// SPDX-License-Identifier: Apache-2.0
// The UI thread draws a camera's picture only when it changes (the clock's
// colon once a second, ON AIR's dots twice a second, DRAW after each stroke);
// the camera task encodes it on the hardware JPEG engine and offers it to
// usbx, which repeats the newest JPEG at the PC's frame rate.
//
// Text signs and the no-module card are designed in 206x146 preview units, so
// they are drawn at a third of 640x480 and scaled up 3x: the sign fills the
// frame and its dot-matrix type stays crisp. DRAW strokes are kept in
// 640-wide units and are drawn at full size.
//
// The capture worker owns native sensor frames; the preview worker owns vision. USB gets
// the full native field of view; only the independent local preview is cropped.
// MMAP loans return through the USB completion callback before QBUF or teardown.
#include "usbd_cam.h"

#include <stdatomic.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bsp/esp_mosaico.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_pm.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "esp_video_ioctl.h"
#include "factory_camera_preview.h"
#include "factory_imu.h"
#include "factory_vision.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "mosaico_module_camera.h"
#include "mosaico_module_mgr.h"
#include "usbd_jpeg.h"
#include "usbd_camera_sensor.h"
#include "usbd_camera_jpeg_preview.h"
#include "usbd_camera_yuv_pack.h"
#include "usbd_camera_cards.h"
#include "usbd_camera_capture_pool.h"
#include "usbd_camera_preview_packet.h"
#include "usbd_camera_preview_budget.h"
#include "usbd_camera_capture_clock.h"
#include "usbd_camera_capture_recovery.h"
#include "usbd_camera_preview_accel.h"
#include "usbx_camera.h"

static const char *TAG = "usbd_cam";

/* The private, pinned DVP controller owns these bounded counters. */
extern int factory_camera_dvp_diagnostics(char *out, size_t capacity);

#define W USBX_CAMERA_W
#define H USBX_CAMERA_H
#define SCALE 3
#define SW 214 /* W / SCALE rounded up; the 2 spare output columns are cut */
#define SH (H / SCALE)
#define QUALITY 80
#define JPEG_CAP (128 * 1024)
#define POOL 3 /* the one usbx repeats, the one on the wire, the one being encoded */
#define TASK_STACK 4096
#define TASK_PRIO 5
#define LOG_MS 10000
#define REAL_POOL 2
#define REAL_JPEG_CAP (512U * 1024U)
#define PREPARE_MS 6000
#define LIVE_STALL_US 3000000
#define LIVE_RETRY_US 1000000
#define LIVE_CLOSE_RETRY_US 250000
/* The pinned esp-video DVP device uses controller zero. */
#define LIVE_DVP_CONTROLLER 0U
/* The factory algorithms run only on this cropped local preview. */
#define ANALYSIS_W 480U
#define ANALYSIS_H 360U
#define ANALYSIS_PIXELS ((size_t)ANALYSIS_W * ANALYSIS_H)
/* a flatter frame is shown as it is, not as stretched noise */
#define STRETCH_MIN 24
#define PREVIEW_W (W / 2)
#define PREVIEW_H (H / 2)
#define PREVIEW_PIXELS ((size_t)PREVIEW_W * PREVIEW_H)
#define PREVIEW_MAX_AGE_MS 3000
#define PREVIEW_MAILBOX_BYTES USBD_CAMERA_JPEG_PREVIEW_MAX_INPUT_BYTES
#define PREVIEW_TASK_STACK 8192
#define IMU_TASK_STACK 6144
#define CAPTURE_CORE 0
#define PREVIEW_CORE 1

static struct {
    atomic_int sign;
    atomic_uint strokes;
    atomic_bool module;
    atomic_uint module_epoch;
    atomic_bool present, error;
    atomic_int analysis_mode, analysis_status, regions;
    atomic_bool flip, flash_requested, flash;
    atomic_bool page_open;
    atomic_bool sign_requested, sign_buffers;
    atomic_bool live; /* CAM 1 shows the camera board; cells hold its picture */
    uint8_t cells[USBD_CAM_ROWS][USBD_CAM_COLS];
    portMUX_TYPE cells_mux;
    /* One allocation, two independently pinned planes. The live task alone
     * writes; a UI paint pins one stable plane without ever waiting. */
    uint16_t *preview;
    atomic_int preview_front;
    atomic_int preview_pin[2];
    atomic_uint preview_ms;
    atomic_uint preview_capture_ms[2];
    atomic_uint paint_frames, paint_ms, paint_interval_ms, paint_interval_max_ms, paint_age_ms;
    uint32_t painted_capture_ms; /* UI owner only. */
    /* UI thread */
    uint16_t *small;
    uint32_t key[USBX_CAMS];
    uint32_t sign_commit, sign_bootstrap_ms;
    bool drawn[USBX_CAMS];
    /* The Sign stage is the UI's while ready is false, then its encoder's. */
    uint16_t *stage[USBX_CAMS];
    atomic_uint prepare_seq, prepared_seq;
    atomic_bool preparing;
    SemaphoreHandle_t prepare_done;
    portMUX_TYPE caps_mux;
    usbx_camera_caps_t prepared_caps, advertised_caps;
    TaskHandle_t live_task, preview_task;
    atomic_uint capture_width, capture_height, capture_format, capture_frames, jpeg_bytes;
    atomic_uint preview_frames, usb_frames;
    atomic_uint get_us, real_encode_us;
    atomic_uint raw_buffers_requested, raw_buffers_active;
    atomic_uint clock_requested, clock_active;
    atomic_uint phase_requested, phase_active;
    atomic_uint rate_requested, rate_active;
    atomic_bool selected;
    atomic_bool timing_requested;
    unsigned timing_sequence;
    esp_err_t timing_error;
    uint32_t timing_values[10]; /* Protected by caps_mux. */
    atomic_bool capture_rtc_stack, sign_rtc_stack;
    atomic_int capture_core;
    atomic_bool ready[USBX_CAMS];
    uint8_t *jpg[USBX_CAMS][POOL];
    atomic_bool offered[USBX_CAMS][POOL]; /* claimed for encoding, or held by usbx */
    size_t jpg_cap;
    TaskHandle_t task;
    atomic_uint encodes, encode_us, bytes;
    int64_t log_us, sign_retry_us;
} c = {.cells_mux = portMUX_INITIALIZER_UNLOCKED,
       .caps_mux = portMUX_INITIALIZER_UNLOCKED,
       .preview_front = ATOMIC_VAR_INIT(-1), .raw_buffers_requested = ATOMIC_VAR_INIT(2),
       .clock_requested = ATOMIC_VAR_INIT(1), .rate_requested = ATOMIC_VAR_INIT(25)};

enum { PREVIEW_FREE, PREVIEW_WRITER, PREVIEW_READER };

_Static_assert(PREVIEW_W == 320 && PREVIEW_H == 240, "Local preview assumes the upright 640x480 stage");

/* Only the capture task mutates these handles or returns MMAP frames. */
static struct {
    mosaico_camera_handle_t cam;
    mosaico_camera_frame_t frame;
    bool streaming, closing, frame_pending, withdrawn, idle_withdrawn, jpeg_reserved;
    usbd_camera_sensor_caps_t caps;
    usbd_camera_sensor_format_t source;
    uint16_t target_w, target_h;
    _Atomic(uint8_t *) jpeg[REAL_POOL];
    size_t jpeg_cap[REAL_POOL];
    atomic_bool encoded_loan[REAL_POOL];
    struct {
        mosaico_camera_frame_t frame;
        _Atomic(const uint8_t *) pointer;
        atomic_bool released;
        bool active;
    } loans[2];
    esp_pm_lock_handle_t cpu_lock;
    bool cpu_locked, preview_stopping;
    unsigned preview_stop_seq;
    int64_t retry_us, close_retry_us, started_us, last_frame_us, log_us, module_poll_us;
    int64_t card_us, refresh_us, host_bootstrap_us;
    uint32_t frames, handled_prepare, host_commit, prepared_module_epoch;
    unsigned capture_generation;
    uint64_t get_us, encode_us;
    uint32_t gets, encodes, encode_max_us;
    unsigned pending_prepare, prepare_phase, probe_module_epoch;
    usbx_camera_caps_t probe_caps;
    usbd_camera_preview_budget_t preview_budget;
} live;

/* One bounded private copy crosses tasks. Only WRITING may touch the input
 * storage; only READING owns decoder/vision/IMU state. Inline A/B transfers that
 * same ownership to the capture task for one whole job, never concurrently. */
enum { PMB_IDLE, PMB_WRITING, PMB_READY, PMB_READING, PMB_MAINT };
enum { PJOB_JPEG, PJOB_RGB, PJOB_PACKET };
typedef struct {
    unsigned epoch, module_epoch, kind, mode, pipeline;
    bool flip;
    uint32_t captured_ms, width, height;
    size_t bytes;
} preview_job_t;
static struct {
    atomic_int state, error;
    atomic_bool running, inline_requested, inline_active;
    atomic_uint mode_requested, mode_active;
    atomic_int core;
    atomic_uint epoch, stop_seq, stopped_seq;
    atomic_uint drops, copy_us, copy_max_us, decode_us, decode_max_us;
    atomic_uint process_us, interval_ms, interval_max_ms, mailbox_bytes;
    portMUX_TYPE config_mux;
    uint8_t *data;
    uint16_t *image, *pixels;
    usbd_camera_jpeg_preview_t *decoder;
    factory_vision_t *vision;
    factory_camera_motion_t motion;
    bool vision_failed, previous_flip, imu_started, imu_owned_handle, imu_owned_start;
    int previous_mode;
    int64_t allocation_retry_us, imu_retry_us;
    uint32_t last_publish_ms, previous_epoch;
    atomic_uint published_capture_ms;
    uint8_t cells[USBD_CAM_ROWS][USBD_CAM_COLS];
    uint8_t result_status, result_regions;
    preview_job_t job;
} pv = {.config_mux = portMUX_INITIALIZER_UNLOCKED, .epoch = ATOMIC_VAR_INIT(1)};

/* The PSRAM preview stack must never reach BSP I2C. With IRAM-safe I2C enabled,
 * even the BSP driver's small automatic read buffers must be internal. PMB
 * READING/MAINT serializes callers; this permanent executor owns each hardware
 * request until the synchronous reply, including failed ownership release. */
enum { IMU_SAMPLE, IMU_RELEASE };
static struct {
    TaskHandle_t task;
    SemaphoreHandle_t done;
    StaticSemaphore_t done_storage;
    atomic_bool busy, ready;
    atomic_bool rtc_stack;
    atomic_uint operation, now_ms, motion, stack_free;
    atomic_int result, error;
    int64_t retry_us;
} imu_worker;

/* S31 RTC fast RAM is internal and byte-addressable on both cores, but cannot
 * serve SPI/DVP DMA. Prefer it for peripheral-call stacks so the much smaller
 * DMA-capable heap remains available to the panel while capturing HD frames.
 * Other targets, or an exhausted RTC heap, retain the internal-RAM contract. */
static BaseType_t camera_internal_task(TaskFunction_t task, const char *name, uint32_t stack_bytes,
                                      UBaseType_t priority, BaseType_t core, TaskHandle_t *out)
{
#if CONFIG_IDF_TARGET_ESP32S31 && CONFIG_ESP_SYSTEM_ALLOW_RTC_FAST_MEM_AS_HEAP
    if (xTaskCreatePinnedToCoreWithCaps(task, name, stack_bytes, NULL, priority, out, core,
                            MALLOC_CAP_RTCRAM | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == pdPASS)
        return pdPASS;
#endif
    return xTaskCreatePinnedToCoreWithCaps(task, name, stack_bytes, NULL, priority, out, core,
                                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static void preview_wake(void)
{
    if (c.preview_task)
        xTaskNotifyGive(c.preview_task);
}

void usbd_cam_preview_inline(bool enabled)
{
    usbd_cam_preview_mode(enabled ? 1U : 0U);
}

void usbd_cam_preview_mode(unsigned mode)
{
    if (mode > 8U)
        return;
    atomic_store(&pv.mode_requested, mode);
    atomic_store(&pv.inline_requested, mode == 1U);
    atomic_store(&c.paint_ms, 0);
    atomic_store(&c.paint_interval_max_ms, 0);
    preview_wake();
}

void usbd_cam_capture_buffers(unsigned count)
{
    if (count != 1U && count != 2U)
        return;
    atomic_store(&c.raw_buffers_requested, count);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

void usbd_cam_capture_clock(unsigned divider)
{
    if (divider != 1U && divider != 2U)
        return;
    atomic_store(&c.clock_requested, divider);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

void usbd_cam_capture_phase(unsigned step)
{
    if (step > 3U)
        return;
    atomic_store(&c.phase_requested, step);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

void usbd_cam_capture_rate(unsigned fps)
{
    if (fps != 15U && fps != 25U)
        return;
    atomic_store(&c.rate_requested, fps);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

void usbd_cam_selected(bool selected)
{
    atomic_store(&c.selected, selected);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

void usbd_cam_capture_recovery(bool enabled)
{
    usbd_camera_capture_recovery_enable(enabled);
}

int usbd_cam_capture_recovery_diagnostics(char *out, size_t capacity)
{
    int n = usbd_camera_capture_recovery_stats(out, capacity);
    if (n < 1 || (size_t)n >= capacity)
        return n;
    size_t offset = (size_t)n - 1U;
    n = snprintf(out + offset, capacity - offset, ",\"dvp\":");
    if (n < 0 || (size_t)n >= capacity - offset)
        return (int)capacity;
    offset += (size_t)n;
    n = factory_camera_dvp_diagnostics(out + offset, capacity - offset);
    if (n < 0 || (size_t)n >= capacity - offset)
        return (int)capacity;
    offset += (size_t)n;
    uint32_t values[10];
    unsigned sequence;
    esp_err_t error;
    portENTER_CRITICAL(&c.caps_mux);
    memcpy(values, c.timing_values, sizeof(values));
    sequence = c.timing_sequence;
    error = c.timing_error;
    portEXIT_CRITICAL(&c.caps_mux);
    n = snprintf(out + offset, capacity - offset,
                 ",\"timing\":{\"seq\":%u,\"error\":%d,\"regs\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]}}",
                 sequence, error, (unsigned)values[0], (unsigned)values[1], (unsigned)values[2],
                 (unsigned)values[3], (unsigned)values[4], (unsigned)values[5], (unsigned)values[6],
                 (unsigned)values[7], (unsigned)values[8], (unsigned)values[9]);
    return n < 0 ? n : (int)offset + n;
}

void usbd_cam_capture_timing_request(void)
{
    atomic_store(&c.timing_requested, true);
    if (c.live_task)
        xTaskNotifyGive(c.live_task);
}

static void preview_policy_apply(void)
{
    unsigned mode = atomic_load(&pv.mode_requested);
    atomic_store(&pv.mode_active, mode);
    atomic_store(&pv.inline_active, mode == 1U);
}

static void preview_epoch_bump(void)
{
    atomic_fetch_add_explicit(&pv.epoch, 1, memory_order_release);
}

usbd_sign_t usbd_cam_sign(void)
{
    return (usbd_sign_t)atomic_load(&c.sign);
}

void usbd_cam_set_sign(usbd_sign_t sign)
{
    atomic_store(&c.sign, (int)sign);
}

void usbd_cam_sign_changed(void)
{
    atomic_fetch_add(&c.strokes, 1);
}

bool usbd_cam_module(void)
{
    return atomic_load(&c.module);
}

void usbd_cam_control(usbd_camera_control_t control, int value)
{
    bool changed = false;
    portENTER_CRITICAL(&pv.config_mux);
    if (control == PCC_ANALYSIS && value >= PCM_PREVIEW && value <= PCM_BLUE) {
        changed = atomic_load(&c.analysis_mode) != value;
        atomic_store(&c.analysis_mode, value);
    } else if (control == PCC_FLIP) {
        changed = atomic_load(&c.flip) != (value != 0);
        atomic_store(&c.flip, value != 0);
    } else if (control == PCC_FLASH) {
        atomic_store(&c.flash_requested, value != 0);
    }
    if (changed)
        preview_epoch_bump();
    portEXIT_CRITICAL(&pv.config_mux);
    if (changed)
        preview_wake();
}

void usbd_cam_snapshot(usbd_snapshot_t *out)
{
    out->cam_module = atomic_load(&c.module) || atomic_load(&c.present);
    out->camera_error = atomic_load(&c.error);
    out->camera_analysis_mode = (uint8_t)atomic_load(&c.analysis_mode);
    out->camera_analysis_status = (uint8_t)atomic_load(&c.analysis_status);
    out->camera_regions = (uint8_t)atomic_load(&c.regions);
    out->camera_flip = atomic_load(&c.flip);
    out->camera_flash = atomic_load(&c.flash);
}

bool usbd_cam_live_cells(uint8_t out[USBD_CAM_ROWS][USBD_CAM_COLS])
{
    if (!atomic_load(&c.live)) {
        return false;
    }
    portENTER_CRITICAL(&c.cells_mux);
    memcpy(out, c.cells, sizeof(c.cells));
    portEXIT_CRITICAL(&c.cells_mux);
    return true;
}

/* The live task owns stage[0] throughout this call. If the UI still has the
 * back plane pinned, skip this local update and keep the published frame. */
static void preview_metric_max(atomic_uint *maximum, unsigned value)
{
    unsigned old = atomic_load(maximum);
    while (old < value && !atomic_compare_exchange_weak(maximum, &old, value)) {
    }
}

static bool preview_job_current(const preview_job_t *job)
{
    return job->epoch == atomic_load_explicit(&pv.epoch, memory_order_acquire) &&
           job->module_epoch == atomic_load(&c.module_epoch) && atomic_load(&c.module) && atomic_load(&pv.running) &&
           atomic_load(&c.page_open) && job->mode == (unsigned)atomic_load(&c.analysis_mode) &&
           job->flip == atomic_load(&c.flip);
}

static bool preview_publish(const uint16_t *source, unsigned width, unsigned height, const preview_job_t *job)
{
    if (!c.preview || !preview_job_current(job))
        return false;
    int front = atomic_load_explicit(&c.preview_front, memory_order_acquire);
    int back = front == 0 ? 1 : 0;
    int idle = PREVIEW_FREE;
    if (!atomic_compare_exchange_strong_explicit(&c.preview_pin[back], &idle, PREVIEW_WRITER, memory_order_acquire,
                                                 memory_order_relaxed))
        return false;
    uint16_t *dst = c.preview + (size_t)back * PREVIEW_PIXELS;
    if (width == PREVIEW_W && height == PREVIEW_H) {
        memcpy(dst, source, PREVIEW_PIXELS * sizeof(uint16_t));
    } else for (int y = 0; y < PREVIEW_H; y++) {
        const uint16_t *src = source + (size_t)((unsigned)y * height / PREVIEW_H) * width;
        for (int x = 0; x < PREVIEW_W; x++)
            dst[(size_t)y * PREVIEW_W + x] = src[(unsigned)x * width / PREVIEW_W];
    }
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
    bool published = false;
    portENTER_CRITICAL(&pv.config_mux);
    if (preview_job_current(job) && now_ms - job->captured_ms <= PREVIEW_MAX_AGE_MS) {
        portENTER_CRITICAL(&c.cells_mux);
        memcpy(c.cells, pv.cells, sizeof(c.cells));
        portEXIT_CRITICAL(&c.cells_mux);
        atomic_store(&c.analysis_status, pv.result_status);
        atomic_store(&c.regions, pv.result_regions);
        atomic_store_explicit(&c.preview_ms, now_ms, memory_order_relaxed);
        atomic_store_explicit(&c.preview_capture_ms[back], job->captured_ms, memory_order_relaxed);
        atomic_store(&pv.published_capture_ms, job->captured_ms);
        atomic_store_explicit(&c.preview_pin[back], PREVIEW_FREE, memory_order_release);
        atomic_store_explicit(&c.preview_front, back, memory_order_release);
        atomic_store(&c.live, true);
        published = true;
    }
    portEXIT_CRITICAL(&pv.config_mux);
    if (!published)
        atomic_store_explicit(&c.preview_pin[back], PREVIEW_FREE, memory_order_release);
    if (published) {
        if (pv.last_publish_ms) {
            unsigned interval = now_ms - pv.last_publish_ms;
            atomic_store(&pv.interval_ms, interval);
            preview_metric_max(&pv.interval_max_ms, interval);
        }
        pv.last_publish_ms = now_ms;
        atomic_fetch_add(&c.preview_frames, 1);
    }
    return published;
}

bool usbd_cam_paint_preview(pg_t *g, prect_t r)
{
    if (!g || !g->px || g->stride <= 0 || r.w <= 0 || r.h <= 0 || !c.preview || !atomic_load(&c.live) ||
        !atomic_load(&c.module)) {
        return false;
    }
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - atomic_load_explicit(&c.preview_ms, memory_order_acquire) > PREVIEW_MAX_AGE_MS) {
        return false;
    }
    int pinned = -1;
    for (int attempt = 0; attempt < 2; attempt++) {
        int front = atomic_load_explicit(&c.preview_front, memory_order_acquire);
        if (front < 0) {
            return false;
        }
        int idle = PREVIEW_FREE;
        if (!atomic_compare_exchange_strong_explicit(&c.preview_pin[front], &idle, PREVIEW_READER, memory_order_acquire,
                                                     memory_order_relaxed)) {
            continue;
        }
        if (front == atomic_load_explicit(&c.preview_front, memory_order_acquire)) {
            pinned = front;
            break;
        }
        atomic_store_explicit(&c.preview_pin[front], PREVIEW_FREE, memory_order_release);
    }
    if (pinned < 0) {
        return false;
    }
    prect_t clip = prect_intersect(r, g->clip);
    clip = prect_intersect(clip, prect(0, 0, g->stride < PG_W ? g->stride : PG_W, PG_H));
    const uint16_t *plane = c.preview + (size_t)pinned * PREVIEW_PIXELS;
    uint32_t captured_ms = atomic_load_explicit(&c.preview_capture_ms[pinned], memory_order_relaxed);
    if (!prect_empty(clip)) {
        /* Exact nearest-neighbor stepping with a remainder accumulator avoids
         * a divide for every pixel and keeps arbitrary clipped rows aligned. */
        int first_num = (clip.x - r.x) * PREVIEW_W;
        int first_x = first_num / r.w, first_rem = first_num % r.w;
        int step = PREVIEW_W / r.w, rem_step = PREVIEW_W % r.w;
        for (int y = clip.y; y < clip.y + clip.h; y++) {
            int sy = (y - r.y) * PREVIEW_H / r.h;
            const uint16_t *src = plane + (size_t)sy * PREVIEW_W;
            uint16_t *dst = g->px + (size_t)y * g->stride + clip.x;
            int sx = first_x, rem = first_rem;
            for (int x = 0; x < clip.w; x++) {
                dst[x] = src[sx];
                sx += step;
                rem += rem_step;
                if (rem >= r.w) {
                    sx++;
                    rem -= r.w;
                }
            }
        }
        if (c.painted_capture_ms != captured_ms) {
            uint32_t previous = atomic_exchange(&c.paint_ms, now);
            if (previous) {
                atomic_store(&c.paint_interval_ms, now - previous);
                preview_metric_max(&c.paint_interval_max_ms, now - previous);
            }
            atomic_store(&c.paint_age_ms, now - captured_ms);
            atomic_fetch_add(&c.paint_frames, 1);
            c.painted_capture_ms = captured_ms;
        }
    }
    atomic_store_explicit(&c.preview_pin[pinned], PREVIEW_FREE, memory_order_release);
    return true;
}

static void preview_init(void)
{
    c.preview = heap_caps_malloc(PREVIEW_PIXELS * 2 * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    atomic_store(&c.preview_front, -1);
    atomic_store(&c.preview_pin[0], PREVIEW_FREE);
    atomic_store(&c.preview_pin[1], PREVIEW_FREE);
    atomic_store(&c.preview_ms, 0);
    if (!c.preview) {
        ESP_LOGW(TAG, "local color preview unavailable: cannot allocate %u PSRAM bytes",
                 (unsigned)(PREVIEW_PIXELS * 2 * sizeof(uint16_t)));
    }
}

/* Initialization failure only, before the application can enter its UI loop. */
static void preview_init_failed(void)
{
    heap_caps_free(c.preview);
    c.preview = NULL;
    atomic_store(&c.preview_front, -1);
}

esp_err_t usbd_cam_peek_jpeg(uint8_t *out, size_t cap, size_t *size)
{
    ESP_RETURN_ON_FALSE(out && size, ESP_ERR_INVALID_ARG, TAG, "snapshot arguments");
    *size = 0;
    ESP_RETURN_ON_FALSE(c.preview && atomic_load(&c.live), ESP_ERR_INVALID_STATE, TAG, "camera is not live");
    size_t allocated = 0;
    uint16_t *stage = usbd_jpeg_alloc((size_t)W * H * 2, false, &allocated);
    if (!stage)
        return ESP_ERR_NO_MEM;
    int pinned = -1;
    for (int attempt = 0; attempt < 2; attempt++) {
        int front = atomic_load_explicit(&c.preview_front, memory_order_acquire);
        if (front < 0) {
            heap_caps_free(stage);
            return ESP_ERR_INVALID_STATE;
        }
        int idle = PREVIEW_FREE;
        if (!atomic_compare_exchange_strong_explicit(&c.preview_pin[front], &idle, PREVIEW_READER,
                                                     memory_order_acquire, memory_order_relaxed)) {
            continue;
        }
        if (front == atomic_load_explicit(&c.preview_front, memory_order_acquire)) {
            pinned = front;
            break;
        }
        atomic_store_explicit(&c.preview_pin[front], PREVIEW_FREE, memory_order_release);
    }
    if (pinned < 0) {
        heap_caps_free(stage);
        return ESP_ERR_TIMEOUT;
    }
    const uint16_t *plane = c.preview + (size_t)pinned * PREVIEW_PIXELS;
    for (unsigned py = 0; py < PREVIEW_H; py++) {
        const uint16_t *src = plane + (size_t)py * PREVIEW_W;
        uint16_t *row0 = stage + (size_t)(py * 2U) * W;
        for (unsigned px = 0; px < PREVIEW_W; px++) {
            uint16_t v = src[px];
            row0[px * 2U] = v;
            row0[px * 2U + 1U] = v;
        }
        memcpy(row0 + W, row0, (size_t)W * sizeof(uint16_t));
    }
    atomic_store_explicit(&c.preview_pin[pinned], PREVIEW_FREE, memory_order_release);
    esp_err_t err = usbd_jpeg_encode_rgb565(stage, W, H, QUALITY, false, out, cap, size);
    heap_caps_free(stage);
    return err;
}

int usbd_cam_paint_diagnostics(char *out, size_t cap)
{
    /* Keep optional measurements outside the fixed 1024-byte legacy reply. */
    return snprintf(out, cap,
        "{\"paint_frames\":%u,\"paint_interval_ms\":%u,\"paint_interval_max_ms\":%u,\"paint_age_ms\":%u}",
        atomic_load(&c.paint_frames), atomic_load(&c.paint_interval_ms),
        atomic_load(&c.paint_interval_max_ms), atomic_load(&c.paint_age_ms));
}

int usbd_cam_diagnostics(char *out, size_t cap)
{
    unsigned accel[3];
    usbd_camera_preview_accel_diagnostics(accel);
    usbx_camera_request_t request = {0};
    usbx_camera_get_request(0, &request);
    return snprintf(out, cap,
                    "{\"psram_bytes\":%u,\"free_psram\":%u,\"largest_psram\":%u,"
                    "\"free_internal\":%u,\"source_width\":%u,\"source_height\":%u,"
                    "\"source_fourcc\":%u,\"capture_frames\":%u,\"preview_frames\":%u,"
                    "\"usb_frames\":%u,\"jpeg_bytes\":%u,\"usb_width\":%u,\"usb_height\":%u,"
                    "\"usb_generation\":%u,\"committed\":%s,\"error\":%s,\"regions\":%u,"
                    "\"inline_requested\":%s,\"inline_active\":%s,\"preview_state\":%d,\"preview_dropped\":%u,"
                    "\"copy_us\":%u,\"copy_max_us\":%u,\"decode_us\":%u,\"decode_max_us\":%u,"
                    "\"process_us\":%u,\"interval_ms\":%u,\"interval_max_ms\":%u,"
                    "\"mailbox_bytes\":%u,\"preview_error\":%d,\"sign_allocated\":%s,\"preview_age_ms\":%u,"
                    "\"imu_internal\":%s,\"imu_error\":%d,\"imu_stack_free\":%u,"
                    "\"dma_free\":%u,\"dma_largest\":%u,\"rtc_free\":%u,"
                    "\"capture_rtc_stack\":%s,\"imu_rtc_stack\":%s,\"sign_rtc_stack\":%s,\"raw_pool_bytes\":%u,"
                    "\"capture_core\":%d,\"preview_core\":%d,\"preview_mode\":%u,\"ppa\":[%u,%u,%u],\"pipe\":[%u,%u,%u,%u,%u],\"buf\":%u,\"analysis\":%u}",
                    (unsigned)esp_psram_get_size(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), atomic_load(&c.capture_width),
                    atomic_load(&c.capture_height), atomic_load(&c.capture_format), atomic_load(&c.capture_frames),
                    atomic_load(&c.preview_frames), atomic_load(&c.usb_frames), atomic_load(&c.jpeg_bytes),
                    request.width, request.height, (unsigned)request.generation, request.committed ? "true" : "false",
                    atomic_load(&c.error) ? "true" : "false", atomic_load(&c.regions),
                    atomic_load(&pv.inline_requested) ? "true" : "false",
                    atomic_load(&pv.inline_active) ? "true" : "false", atomic_load(&pv.state), atomic_load(&pv.drops),
                    atomic_load(&pv.copy_us), atomic_load(&pv.copy_max_us), atomic_load(&pv.decode_us),
                    atomic_load(&pv.decode_max_us), atomic_load(&pv.process_us), atomic_load(&pv.interval_ms),
                    atomic_load(&pv.interval_max_ms), atomic_load(&pv.mailbox_bytes), atomic_load(&pv.error),
                    atomic_load(&c.sign_buffers) ? "true" : "false",
                    atomic_load(&c.live)
                        ? (unsigned)((uint32_t)(esp_timer_get_time() / 1000) - atomic_load(&pv.published_capture_ms))
                        : 0U,
                    atomic_load(&imu_worker.ready) ? "true" : "false", atomic_load(&imu_worker.error),
                    atomic_load(&imu_worker.stack_free),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_RTCRAM),
                    atomic_load(&c.capture_rtc_stack) ? "true" : "false",
                    atomic_load(&imu_worker.rtc_stack) ? "true" : "false",
                    atomic_load(&c.sign_rtc_stack) ? "true" : "false",
                    (unsigned)(USBD_CAMERA_CAPTURE_BUFFERS * usbd_camera_backup_pool_capacity()), atomic_load(&c.capture_core),
                    atomic_load(&pv.core), atomic_load(&pv.mode_active), accel[0], accel[1], accel[2],
                    atomic_load(&c.get_us), atomic_load(&c.real_encode_us), atomic_load(&c.clock_active),
                    atomic_load(&c.phase_active),
                    atomic_load(&c.rate_active),
                    atomic_load(&c.raw_buffers_active),
                    (unsigned)atomic_load(&c.analysis_mode));
}

/* ---- module detection --------------------------------------------------- */
static void module_seen(const mosaico_module_mgr_info_t *info)
{
    if (info->slot != MOSAICO_MODULE_MGR_SLOT_LEFT) {
        return;
    }
    bool cam = info->presence == MOSAICO_MODULE_PRESENCE_PRESENT &&
               info->descriptor_state == MOSAICO_MODULE_DESCRIPTOR_VALID &&
               info->eeprom.board_type == MOSAICO_BOARD_TYPE_CAMERA;
    bool present = info->presence != MOSAICO_MODULE_PRESENCE_ABSENT;
    bool changed = atomic_exchange(&c.module, cam) != cam;
    changed |= atomic_exchange(&c.present, present) != present;
    if (changed)
        atomic_fetch_add(&c.module_epoch, 1);
    if (info->presence == MOSAICO_MODULE_PRESENCE_ABSENT) {
        atomic_store(&c.error, false);
    } else if (!cam) {
        atomic_store(&c.error, true);
    }
    if (info->presence != MOSAICO_MODULE_PRESENCE_UNKNOWN) {
        ESP_LOGI(TAG, "left slot: %s, board type 0x%02x, descriptor %d -> camera module %s",
                 info->presence == MOSAICO_MODULE_PRESENCE_PRESENT ? "present" : "empty", info->eeprom.board_type,
                 info->descriptor_state, cam ? "fitted" : "absent");
    }
}

static void on_module(const mosaico_module_mgr_event_t *ev, void *ctx)
{
    (void)ctx;
    module_seen(&ev->info);
}

static void start_detection(void)
{
    mosaico_module_subscription_t sub;
    mosaico_module_mgr_info_t info;
    esp_err_t err = mosaico_module_mgr_init(NULL);
    if (err == ESP_OK) {
        err = mosaico_module_mgr_subscribe(on_module, NULL, &sub);
    }
    if (err == ESP_OK) {
        err = mosaico_module_mgr_get_info(MOSAICO_MODULE_MGR_SLOT_LEFT, &info);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "module detection unavailable (%s); CAM 1 shows the no-module card", esp_err_to_name(err));
        return;
    }
    module_seen(&info);
}

/* ---- pictures (UI thread) ------------------------------------------------ */
static void upscale(const uint16_t *src, uint16_t *dst)
{
    for (int y = 0; y < SH; y++) {
        uint16_t *row = dst + (size_t)y * SCALE * W;
        const uint16_t *s = src + (size_t)y * SW;
        for (int x = 0, sx = 0; x < W; sx++) {
            uint16_t v = s[sx];
            for (int k = 0; k < SCALE && x < W; k++) {
                row[x++] = v;
            }
        }
        for (int k = 1; k < SCALE; k++) {
            memcpy(row + (size_t)k * W, row, W * sizeof(uint16_t));
        }
    }
}

static uint32_t picture_key(int cam, uint32_t now)
{
    if (cam == 0) {
        /* also catches a language change */
        return (uint32_t)atomic_load(&c.module) << 31 ^ now / 2000;
    }
    usbd_sign_t sign = usbd_cam_sign();
    uint32_t phase;
    switch (sign) {
    case PSIGN_CLOCK:
        phase = now / 1000;
        break;
    case PSIGN_ONAIR:
        phase = now / 500;
        break;
    case PSIGN_DRAW:
        phase = atomic_load(&c.strokes);
        break;
    default:
        phase = now / 2000;
        break;
    }
    return (uint32_t)sign << 28 ^ phase;
}

void usbd_cam_ui_tick(usbd_app_t *app, uint32_t now)
{
    if (!c.task) {
        return;
    }
    const char *page = usbd_app_page_name(app);
    bool open = strcmp(page, "camera") == 0 || strcmp(page, "draw") == 0;
    portENTER_CRITICAL(&pv.config_mux);
    bool page_changed = atomic_load(&c.page_open) != open;
    atomic_store(&c.page_open, open);
    if (page_changed) {
        preview_epoch_bump();
        if (!open) {
            atomic_store(&c.live, false);
            atomic_store_explicit(&c.preview_front, -1, memory_order_release);
        }
    }
    portEXIT_CRITICAL(&pv.config_mux);
    if (page_changed)
        preview_wake();
    if (!open)
        atomic_store(&c.flash_requested, false);
    const int i = 1;
    usbx_camera_request_t sign_request = {0};
    usbx_camera_get_request(i, &sign_request);
    if (sign_request.committed && sign_request.commit_id != c.sign_commit) {
        c.sign_commit = sign_request.commit_id;
        c.sign_bootstrap_ms = now + 8000U;
    }
    bool sign_host = sign_request.committed && (usbx_camera_streaming(i) || (int32_t)(c.sign_bootstrap_ms - now) > 0);
    atomic_store(&c.sign_requested, sign_host);
    if (!sign_host) {
        c.drawn[i] = false;
        return;
    }
    if (!atomic_load_explicit(&c.sign_buffers, memory_order_acquire)) {
        xTaskNotifyGive(c.task);
        return;
    }
    uint32_t key = picture_key(i, now);
    if ((c.drawn[i] && key == c.key[i]) || atomic_load(&c.ready[i]))
        return;
    if (usbd_cam_sign() == PSIGN_DRAW) {
        pg_t g = {c.stage[i], W, prect(0, 0, W, H)};
        usbd_app_render_sign(app, &g, g.clip, now);
    } else {
        pg_t g = {c.small, SW, prect(0, 0, SW, SH)};
        usbd_app_render_sign(app, &g, g.clip, now);
        upscale(c.small, c.stage[i]);
    }
    c.key[i] = key;
    c.drawn[i] = true;
    atomic_store(&c.ready[i], true);
    xTaskNotifyGive(c.task);
}

/* ---- encoding (camera task) ---------------------------------------------- */
static void on_done(int cam, uint8_t *jpeg, void *ctx)
{
    (void)ctx;
    if (cam == 0) {
        for (int k = 0; k < 2; k++) {
            if (atomic_load_explicit(&live.loans[k].pointer, memory_order_acquire) == jpeg) {
                atomic_store_explicit(&live.loans[k].released, true, memory_order_release);
                if (c.live_task)
                    xTaskNotifyGive(c.live_task);
                return;
            }
        }
        for (int k = 0; k < REAL_POOL; k++) {
            if (live.jpeg[k] == jpeg) {
                atomic_store(&live.encoded_loan[k], false);
                if (c.live_task)
                    xTaskNotifyGive(c.live_task);
                return;
            }
        }
    } else {
        for (int k = 0; k < POOL; k++) {
            if (c.jpg[cam][k] == jpeg)
                atomic_store(&c.offered[cam][k], false);
        }
    }
}

/* Both tasks encode: each claims a free JPEG buffer of the camera first. */
static void encode(int cam, const uint16_t *src, bool full_chroma)
{
    int k = 0;
    for (; k < POOL; k++) {
        bool idle = false;
        if (atomic_compare_exchange_strong(&c.offered[cam][k], &idle, true)) {
            break;
        }
    }
    if (k == POOL) {
        /* usbx holds at most two; try again with the next picture */
        return;
    }
    int64_t t0 = esp_timer_get_time();
    size_t n = 0;
    /* one byte stays spare for usbx */
    esp_err_t err = usbd_jpeg_encode_rgb565(src, W, H, QUALITY, full_chroma, c.jpg[cam][k], c.jpg_cap - 1, &n);
    if (err != ESP_OK || !n) {
        atomic_store(&c.offered[cam][k], false);
        ESP_LOGW(TAG, "CAM %d encode failed (%s)", cam + 1, esp_err_to_name(err));
        return;
    }
    usbx_camera_offer(cam, c.jpg[cam][k], n);
    atomic_fetch_add(&c.encodes, 1);
    atomic_fetch_add(&c.encode_us, (uint32_t)(esp_timer_get_time() - t0));
    atomic_fetch_add(&c.bytes, (uint32_t)n);
}

/* Publish the Sign storage once, only after the host requests Sign frames.
 * Legacy USB can retain its last still across reset, so published storage is
 * deliberately kept for the app lifetime and never freed on stream closure. */
static bool sign_storage(void)
{
    if (atomic_load_explicit(&c.sign_buffers, memory_order_acquire))
        return true;
    if (esp_timer_get_time() < c.sign_retry_us)
        return false;
    uint16_t *small = heap_caps_calloc((size_t)SW * SH, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    uint16_t *stage = usbd_jpeg_alloc((size_t)W * H * 2, false, NULL);
    uint8_t *jpeg[POOL] = {0};
    size_t capacity = 0;
    bool valid = small && stage;
    for (int k = 0; k < POOL && valid; k++) {
        jpeg[k] = usbd_jpeg_alloc(JPEG_CAP, true, &capacity);
        valid = jpeg[k] != NULL;
    }
    if (!valid) {
        heap_caps_free(small);
        heap_caps_free(stage);
        for (int k = 0; k < POOL; k++)
            heap_caps_free(jpeg[k]);
        c.sign_retry_us = esp_timer_get_time() + 1000000;
        return false;
    }
    c.small = small;
    c.stage[1] = stage;
    c.jpg_cap = capacity;
    for (int k = 0; k < POOL; k++)
        c.jpg[1][k] = jpeg[k];
    atomic_store_explicit(&c.sign_buffers, true, memory_order_release);
    return true;
}

static void cam_task(void *arg)
{
    (void)arg;
    volatile uint8_t stack_marker = 0;
    atomic_store(&c.sign_rtc_stack, esp_ptr_in_rtc_dram_fast((const void *)&stack_marker));
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LOG_MS));
        if (atomic_load(&c.sign_requested))
            (void)sign_storage();
        for (int i = 1; i < USBX_CAMS; i++) {
            if (atomic_load(&c.ready[i])) {
                /* full chroma keeps the orange type's edges clean */
                encode(i, c.stage[i], true);
                atomic_store(&c.ready[i], false);
            }
        }
        int64_t now = esp_timer_get_time();
        if (now - c.log_us >= LOG_MS * 1000LL) {
            unsigned n = atomic_exchange(&c.encodes, 0);
            unsigned us = atomic_exchange(&c.encode_us, 0), bytes = atomic_exchange(&c.bytes, 0);
            if (n) {
                ESP_LOGI(TAG, "encoded %u pictures in %lld ms, %u us and %u bytes each", n,
                         (long long)((now - c.log_us) / 1000), us / n, bytes / n);
            }
            c.log_us = now;
        }
    }
}

/* ---- CAM 1 live (live task) ---------------------------------------------- */
/* Reuse the factory's exact converter and recognition algorithms. Only the
 * final 4:3 scaling and PORT's pinned preview publication are adapters. */
static void vision_close(void)
{
    heap_caps_free(pv.vision);
    pv.vision = NULL;
    pv.vision_failed = false;
    memset(&pv.motion, 0, sizeof(pv.motion));
    pv.result_regions = 0;
    pv.result_status = FACTORY_VISION_READY;
}

static esp_err_t camera_cpu_acquire(void)
{
#ifdef CONFIG_PM_ENABLE
    if (!live.cpu_lock) {
        ESP_RETURN_ON_ERROR(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "usbd_camera", &live.cpu_lock), TAG,
                            "camera CPU lock");
    }
    if (!live.cpu_locked) {
        ESP_RETURN_ON_ERROR(esp_pm_lock_acquire(live.cpu_lock), TAG, "camera CPU lock acquire");
        live.cpu_locked = true;
    }
#endif
    /* PORT currently runs at a fixed 320 MHz with CONFIG_PM_ENABLE disabled. */
    return ESP_OK;
}

static esp_err_t camera_cpu_release(void)
{
#ifdef CONFIG_PM_ENABLE
    if (live.cpu_locked) {
        ESP_RETURN_ON_ERROR(esp_pm_lock_release(live.cpu_lock), TAG, "camera CPU lock release");
        live.cpu_locked = false;
    }
    if (live.cpu_lock) {
        ESP_RETURN_ON_ERROR(esp_pm_lock_delete(live.cpu_lock), TAG, "camera CPU lock delete");
        live.cpu_lock = NULL;
    }
#endif
    return ESP_OK;
}

static unsigned camera_motion_internal(uint32_t now_ms)
{
    if (!pv.imu_started && esp_timer_get_time() >= pv.imu_retry_us) {
        const bsp_imu_config_t config = BSP_IMU_CONFIG_DEFAULT();
        float x, y, z;
        bool existing = bsp_imu_get_handle() != NULL;
        esp_err_t state = existing ? bsp_imu_get_accel(&x, &y, &z) : ESP_ERR_INVALID_STATE;
        if (existing && state != ESP_ERR_INVALID_STATE) {
            /* A transient read failure does not grant ownership of a shared
             * sensor. Borrow it and let later samples recover naturally. */
            pv.imu_started = true;
        } else {
            esp_err_t err = existing ? ESP_OK : bsp_imu_init();
            if (err == ESP_OK && !existing)
                pv.imu_owned_handle = true;
            if (err == ESP_OK)
                err = bsp_imu_start(&config);
            if (err == ESP_OK) {
                pv.imu_started = pv.imu_owned_start = true;
            } else {
                if (pv.imu_owned_handle && bsp_imu_deinit() == ESP_OK)
                    pv.imu_owned_handle = false;
                pv.imu_retry_us = esp_timer_get_time() + 2000000;
            }
        }
    }
    float x, y, z, gx, gy, gz;
    bool available = pv.imu_started && bsp_imu_get_accel(&x, &y, &z) == ESP_OK &&
                     bsp_imu_get_gyro(&gx, &gy, &gz) == ESP_OK && isfinite(x) && isfinite(y) && isfinite(z) &&
                     isfinite(gx) && isfinite(gy) && isfinite(gz);
    int16_t accel[3] = {0}, gyro[3] = {0};
    if (available) {
        float values[6] = {x * 1000.f, y * 1000.f, z * 1000.f, gx * 10.f, gy * 10.f, gz * 10.f};
        for (int i = 0; i < 6; ++i) {
            float value = values[i];
            int16_t quantized = (int16_t)(value < -32767.f ? -32767.f : value > 32767.f ? 32767.f : value);
            if (i < 3)
                accel[i] = quantized;
            else
                gyro[i - 3] = quantized;
        }
    }
    return factory_imu_camera_motion(&pv.motion, available, accel, gyro, now_ms);
}

static esp_err_t camera_imu_release_internal(void)
{
    if (pv.imu_owned_start) {
        ESP_RETURN_ON_ERROR(bsp_imu_stop(), TAG, "camera IMU stop");
        pv.imu_owned_start = false;
    }
    if (pv.imu_owned_handle) {
        ESP_RETURN_ON_ERROR(bsp_imu_deinit(), TAG, "camera IMU release");
        pv.imu_owned_handle = false;
    }
    pv.imu_started = false;
    return ESP_OK;
}

static void camera_imu_task(void *arg)
{
    (void)arg;
    volatile uint8_t stack_marker = 0;
    const bool internal = esp_ptr_internal((const void *)&stack_marker);
    atomic_store(&imu_worker.rtc_stack, esp_ptr_in_rtc_dram_fast((const void *)&stack_marker));
    atomic_store_explicit(&imu_worker.ready, internal, memory_order_release);
    if (!internal)
        ESP_LOGW(TAG, "IMU executor stack is not internal; hardware access disabled");
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        esp_err_t result = ESP_ERR_INVALID_STATE;
        if (internal) {
            unsigned operation = atomic_load_explicit(&imu_worker.operation, memory_order_acquire);
            if (operation == IMU_SAMPLE) {
                unsigned motion = camera_motion_internal(atomic_load(&imu_worker.now_ms));
                atomic_store(&imu_worker.motion, motion);
                result = ESP_OK;
            } else if (operation == IMU_RELEASE) {
                result = camera_imu_release_internal();
            }
        }
        atomic_store(&imu_worker.stack_free, (unsigned)uxTaskGetStackHighWaterMark(NULL));
        atomic_store(&imu_worker.error, result);
        atomic_store_explicit(&imu_worker.result, result, memory_order_release);
        (void)xSemaphoreGive(imu_worker.done);
    }
}

/* Created on first use under the request's busy claim, after radio startup.
 * A failed task allocation leaves the camera usable and is retried later. */
static esp_err_t camera_imu_executor(void)
{
    if (imu_worker.task)
        return ESP_OK;
    if (esp_timer_get_time() < imu_worker.retry_us)
        return ESP_ERR_NO_MEM;
    if (!imu_worker.done)
        imu_worker.done = xSemaphoreCreateBinaryStatic(&imu_worker.done_storage);
    if (!imu_worker.done ||
        camera_internal_task(camera_imu_task, "usbd_cam_imu", IMU_TASK_STACK, TASK_PRIO, PREVIEW_CORE,
                              &imu_worker.task) != pdPASS) {
        imu_worker.retry_us = esp_timer_get_time() + 1000000;
        if (atomic_exchange(&imu_worker.error, ESP_ERR_NO_MEM) != ESP_ERR_NO_MEM)
            ESP_LOGW(TAG, "IMU executor unavailable; retrying without hardware samples");
        return ESP_ERR_NO_MEM;
    }
    imu_worker.retry_us = 0;
    return ESP_OK;
}

static esp_err_t camera_imu_request(unsigned operation, uint32_t now_ms, unsigned *motion)
{
    bool idle = false;
    if (!atomic_compare_exchange_strong_explicit(&imu_worker.busy, &idle, true, memory_order_acquire,
                                                 memory_order_relaxed))
        return ESP_ERR_INVALID_STATE;
    esp_err_t result = camera_imu_executor();
    if (result == ESP_OK) {
        while (xSemaphoreTake(imu_worker.done, 0) == pdTRUE) {
        }
        atomic_store(&imu_worker.now_ms, now_ms);
        atomic_store_explicit(&imu_worker.operation, operation, memory_order_release);
        xTaskNotifyGive(imu_worker.task);
        /* Returning early would let the caller reset pv.motion or release
         * scratch while this request still owns it. BSP I2C calls are bounded. */
        while (xSemaphoreTake(imu_worker.done, portMAX_DELAY) != pdTRUE) {
        }
        result = atomic_load_explicit(&imu_worker.result, memory_order_acquire);
        if (result == ESP_OK && motion)
            *motion = atomic_load(&imu_worker.motion);
    }
    atomic_store_explicit(&imu_worker.busy, false, memory_order_release);
    return result;
}

static unsigned camera_motion(uint32_t now_ms)
{
    unsigned motion = 0;
    esp_err_t result = camera_imu_request(IMU_SAMPLE, now_ms, &motion);
    if (result == ESP_OK)
        return motion;
    /* An unexpected overlapping request still owns pv.motion. */
    if (result == ESP_ERR_INVALID_STATE)
        return 0;
    const int16_t unavailable[3] = {0};
    return factory_imu_camera_motion(&pv.motion, false, unavailable, unavailable, now_ms);
}

static esp_err_t camera_imu_release(void)
{
    if (!pv.imu_owned_start && !pv.imu_owned_handle) {
        pv.imu_started = false;
        return ESP_OK;
    }
    return camera_imu_request(IMU_RELEASE, 0, NULL);
}

static void vision_apply(uint32_t now_ms, int selected, bool flip)
{
    if (selected == PCM_PREVIEW) {
        if (pv.vision || pv.vision_failed)
            vision_close();
        (void)camera_imu_release();
        pv.previous_mode = selected;
        pv.previous_flip = flip;
        return;
    }
    if (!pv.vision && !pv.vision_failed) {
        void *workspace = heap_caps_malloc(factory_vision_workspace_size(), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        pv.vision = factory_vision_init(workspace, factory_vision_workspace_size());
        if (!pv.vision) {
            heap_caps_free(workspace);
            pv.vision_failed = true;
        }
    }
    if (pv.vision && (selected != pv.previous_mode || flip != pv.previous_flip)) {
        factory_vision_reset(pv.vision);
        memset(&pv.motion, 0, sizeof(pv.motion));
    }
    pv.previous_mode = selected;
    pv.previous_flip = flip;
    const factory_vision_mode_t mode = selected == PCM_MOTION ? FACTORY_VISION_MOTION : FACTORY_VISION_COLOR;
    const factory_vision_color_t color =
        selected >= PCM_RED ? (factory_vision_color_t)(selected - PCM_RED) : FACTORY_VISION_RED;
    factory_vision_result_t result = {.status = FACTORY_VISION_UNAVAILABLE};
    factory_vision_set_camera_motion(pv.vision, camera_motion(now_ms));
    factory_vision_process(pv.vision, pv.pixels, ANALYSIS_PIXELS, ANALYSIS_W, ANALYSIS_H, mode, color, now_ms, &result);
    factory_vision_draw(pv.pixels, ANALYSIS_PIXELS, ANALYSIS_W, ANALYSIS_H, &result, mode, color);
    pv.result_status = result.status;
    pv.result_regions = result.count;
}

/* Pixel work is independent of the clean host stream. No annotations, local
 * mirror or crop are ever written into the native sensor JPEG. */

static bool live_cells(const preview_job_t *packet)
{
    uint8_t cells[USBD_CAM_ROWS][USBD_CAM_COLS];
    int lo = 255, hi = 0;
    for (int r = 0; r < USBD_CAM_ROWS; r++) {
        for (int col = 0; col < USBD_CAM_COLS; col++) {
            const unsigned x = (unsigned)(4 + col * 6) * ANALYSIS_W / 206;
            const unsigned y = (unsigned)(4 + r * 6) * ANALYSIS_H / 146;
            uint16_t p;
            if (packet) {
                if (!usbd_camera_preview_packet_sample(pv.data, atomic_load(&pv.mailbox_bytes),
                        packet->width, packet->height, ANALYSIS_W, ANALYSIS_H, x, y, &p))
                    return false;
            } else
                p = pv.pixels[(size_t)y * ANALYSIS_W + x];
            int v = ((p >> 11) * 8 * 77 + ((p >> 5) & 63) * 4 * 150 + (p & 31) * 8 * 29) >> 8;
            cells[r][col] = (uint8_t)v;
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
        }
    }
    if (hi - lo >= STRETCH_MIN)
        for (int r = 0; r < USBD_CAM_ROWS; r++)
            for (int col = 0; col < USBD_CAM_COLS; col++)
                cells[r][col] = (uint8_t)((cells[r][col] - lo) * 255 / (hi - lo));
    memcpy(pv.cells, cells, sizeof(cells));
    return true;
}

/* Worker-owned teardown preserves IMU ownership until each checked release
 * succeeds. Capture retains its hardware/CPU resources until this acknowledges. */
static esp_err_t preview_cleanup(void)
{
    ESP_RETURN_ON_ERROR(camera_imu_release(), TAG, "preview IMU release");
    ESP_RETURN_ON_ERROR(usbd_camera_preview_accel_close(), TAG, "preview PPA release");
    usbd_camera_jpeg_preview_close(pv.decoder);
    pv.decoder = NULL;
    heap_caps_free(pv.image);
    pv.image = pv.pixels = NULL;
    heap_caps_free(pv.data);
    pv.data = NULL;
    atomic_store(&pv.mailbox_bytes, 0);
    vision_close();
    pv.previous_epoch = pv.last_publish_ms = 0;
    return ESP_OK;
}

/* Exactly the same processor is used by the asynchronous worker and inline A/B.
 * PMB_READING is exclusive ownership of every decoder/vision/IMU member. */
static void preview_process_job(void)
{
    atomic_store(&pv.core, xPortGetCoreID());
    const preview_job_t job = pv.job;
    if (!preview_job_current(&job))
        return;
    int64_t started = esp_timer_get_time();
    esp_err_t error = ESP_OK;
    bool compact = false;
    if (job.kind == PJOB_JPEG) {
        if (!pv.image)
            pv.image = heap_caps_aligned_calloc(128, 1, ANALYSIS_PIXELS * sizeof(uint16_t),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!pv.image)
            error = ESP_ERR_NO_MEM;
        if (error == ESP_OK && !pv.decoder)
            error = usbd_camera_jpeg_preview_open(&pv.decoder);
        if (error == ESP_OK)
            error = usbd_camera_jpeg_preview_decode(pv.decoder, pv.data, job.bytes, job.width, job.height, pv.image,
                                                    ANALYSIS_PIXELS, job.flip);
        pv.pixels = pv.image;
    } else if (job.kind == PJOB_PACKET) {
        bool decoded = false;
        if (job.mode == PCM_PREVIEW && (job.pipeline == 0U || job.pipeline >= 7U) && live_cells(&job))
            compact = usbd_camera_preview_packet_decode_display(pv.data, atomic_load(&pv.mailbox_bytes),
                        job.width, job.height, ANALYSIS_W, ANALYSIS_H, PREVIEW_W, PREVIEW_H);
        if (compact)
            decoded = true;
        else if (job.pipeline == 4U)
            decoded = usbd_camera_preview_packet_decode(pv.data, atomic_load(&pv.mailbox_bytes),
                                                        job.width, job.height, ANALYSIS_W, ANALYSIS_H);
        else
            decoded = usbd_camera_preview_packet_decode_split(pv.data, atomic_load(&pv.mailbox_bytes),
                        job.width, job.height, ANALYSIS_W, ANALYSIS_H,
                        job.pipeline == 5U ? NULL : usbd_camera_preview_accel_transpose,
                        job.pipeline == 6U ? (void *)&job : NULL);
        if (!decoded)
            error = ESP_ERR_INVALID_SIZE;
        pv.pixels = (uint16_t *)pv.data;
    } else {
        pv.pixels = (uint16_t *)pv.data;
    }
    unsigned decode_us = (unsigned)(esp_timer_get_time() - started);
    atomic_store(&pv.decode_us, decode_us);
    preview_metric_max(&pv.decode_max_us, decode_us);
    atomic_store(&pv.error, error);
    if (error == ESP_OK && preview_job_current(&job)) {
        if (pv.previous_epoch != job.epoch) {
            factory_vision_reset(pv.vision);
            memset(&pv.motion, 0, sizeof(pv.motion));
            pv.previous_epoch = job.epoch;
        }
        if (!compact)
            (void)live_cells(NULL);
        vision_apply((uint32_t)(esp_timer_get_time() / 1000), (int)job.mode, job.flip);
        (void)preview_publish(pv.pixels, compact ? PREVIEW_W : ANALYSIS_W,
                              compact ? PREVIEW_H : ANALYSIS_H, &job);
    }
    atomic_store(&pv.process_us, (unsigned)(esp_timer_get_time() - started));
}

static bool preview_service(void)
{
    int state = atomic_load_explicit(&pv.state, memory_order_acquire);
    if (state == PMB_WRITING || state == PMB_READING || state == PMB_MAINT)
        return false;
    unsigned stop = atomic_load(&pv.stop_seq);
    bool close = stop != atomic_load(&pv.stopped_seq) || !atomic_load(&pv.running) || !atomic_load(&c.page_open);
    if (close || state == PMB_IDLE) {
        if (!atomic_compare_exchange_strong_explicit(&pv.state, &state, PMB_MAINT, memory_order_acquire,
                                                     memory_order_relaxed))
            return false;
        if (state == PMB_READY)
            atomic_fetch_add(&pv.drops, 1);
        esp_err_t error = ESP_OK;
        bool update_error = close;
        if (close) {
            error = preview_cleanup();
            if (error == ESP_OK)
                atomic_store_explicit(&pv.stopped_seq, stop, memory_order_release);
        } else {
            preview_policy_apply();
            if (!pv.data && esp_timer_get_time() >= pv.allocation_retry_us) {
                update_error = true;
                /* Exact sampled source rows also hold the in-place consumer
                 * RGB and transpose bitmap. No full-HD raw copy is needed. */
                size_t capacity = atomic_load(&c.capture_format) == V4L2_PIX_FMT_UYVY
                                      ? usbd_camera_preview_packet_size(atomic_load(&c.capture_width),
                                          atomic_load(&c.capture_height), ANALYSIS_W, ANALYSIS_H)
                                      : PREVIEW_MAILBOX_BYTES;
                pv.data = heap_caps_aligned_alloc(128, capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (!pv.data) {
                    error = ESP_ERR_NO_MEM;
                    pv.allocation_retry_us = esp_timer_get_time() + 1000000;
                } else {
                    atomic_store(&pv.mailbox_bytes, (unsigned)capacity);
                    pv.allocation_retry_us = 0;
                }
            }
        }
        if (update_error)
            atomic_store(&pv.error, error);
        atomic_store_explicit(&pv.state, PMB_IDLE, memory_order_release);
        if (c.live_task)
            xTaskNotifyGive(c.live_task);
        return true;
    }
    if (state == PMB_READY && atomic_compare_exchange_strong_explicit(&pv.state, &state, PMB_READING,
                                                                      memory_order_acquire, memory_order_relaxed)) {
        preview_process_job();
        atomic_store_explicit(&pv.state, PMB_IDLE, memory_order_release);
        if (c.live_task)
            xTaskNotifyGive(c.live_task);
        return true;
    }
    return false;
}

static void preview_task(void *argument)
{
    (void)argument;
    for (;;) {
        /* Let the GSP render task (priority4) consume the newest picture
         * before doing another conversion. Modes5/7 retain the original
         * priority for a same-boot comparison; USB/capture keep their own core. */
        unsigned mode = atomic_load(&pv.mode_requested);
        UBaseType_t priority = mode == 5U || mode == 7U ? TASK_PRIO - 1 : TASK_PRIO - 2;
        if (uxTaskPriorityGet(NULL) != priority)
            vTaskPrioritySet(NULL, priority);
        (void)preview_service();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
    }
}

/* Never allocate or wait here. Native JPEG has already been offered to USB;
 * its saved MMAP metadata remains readable because this task alone QBUFs.
 * UYVY packet copying follows the full-resolution hardware encode. */
static bool preview_submit(const mosaico_camera_frame_t *frame, uint32_t captured_ms)
{
    if (!c.preview_task || !atomic_load(&c.page_open) || !atomic_load(&pv.running) ||
        atomic_load(&pv.mode_requested) == 3U)
        return false;
    int idle = PMB_IDLE;
    if (!atomic_compare_exchange_strong_explicit(&pv.state, &idle, PMB_WRITING, memory_order_acquire,
                                                 memory_order_relaxed)) {
        atomic_fetch_add(&pv.drops, 1);
        return false;
    }
    if (!pv.data) {
        atomic_store_explicit(&pv.state, PMB_IDLE, memory_order_release);
        atomic_fetch_add(&pv.drops, 1);
        preview_wake();
        return false;
    }
    /* The producer owns an idle boundary now; a higher-priority capture loop
     * must not starve an A/B change by beating idle worker maintenance. */
    preview_policy_apply();
    preview_job_t job = {.captured_ms = captured_ms, .width = frame->width, .height = frame->height};
    job.pipeline = atomic_load(&pv.mode_active);
    portENTER_CRITICAL(&pv.config_mux);
    job.epoch = atomic_load(&pv.epoch);
    job.module_epoch = atomic_load(&c.module_epoch);
    job.flip = atomic_load(&c.flip);
    job.mode = (unsigned)atomic_load(&c.analysis_mode);
    portEXIT_CRITICAL(&pv.config_mux);
    int64_t started = esp_timer_get_time();
    esp_err_t error = ESP_OK;
    if (frame->pixel_format == V4L2_PIX_FMT_JPEG) {
        job.kind = PJOB_JPEG;
        job.bytes = frame->size;
        if (!frame->data || !job.bytes || job.bytes > atomic_load(&pv.mailbox_bytes))
            error = ESP_ERR_INVALID_SIZE;
        else
            memcpy(pv.data, frame->data, job.bytes);
    } else if (frame->pixel_format == V4L2_PIX_FMT_UYVY) {
        uint32_t stride = frame->bytes_per_line;
        if (!stride && frame->width <= 4096U)
            stride = frame->width * 2U;
        if (job.pipeline == 0U || job.pipeline >= 4U) {
            job.kind = PJOB_PACKET;
            job.bytes = usbd_camera_preview_packet_size(frame->width, frame->height, ANALYSIS_W, ANALYSIS_H);
            if (!job.bytes || job.bytes > atomic_load(&pv.mailbox_bytes) ||
                !usbd_camera_preview_packet_copy(frame->data, frame->size, frame->width, frame->height, stride,
                                                  pv.data, atomic_load(&pv.mailbox_bytes), ANALYSIS_W, ANALYSIS_H,
                                                  job.flip))
                error = ESP_ERR_INVALID_SIZE;
        } else {
            /* Frozen scalar reference for same-boot performance comparisons. */
            job.kind = PJOB_RGB;
            job.bytes = ANALYSIS_PIXELS * sizeof(uint16_t);
            if (job.bytes > atomic_load(&pv.mailbox_bytes) ||
                !factory_camera_preview_convert(frame->data, frame->size, frame->width, frame->height, stride,
                                                  (uint16_t *)pv.data, ANALYSIS_PIXELS, ANALYSIS_W, ANALYSIS_H,
                                                  job.flip))
                error = ESP_ERR_INVALID_SIZE;
        }
    } else {
        error = ESP_ERR_NOT_SUPPORTED;
    }
    unsigned copy_us = (unsigned)(esp_timer_get_time() - started);
    atomic_store(&pv.copy_us, copy_us);
    preview_metric_max(&pv.copy_max_us, copy_us);
    if (error != ESP_OK || !preview_job_current(&job)) {
        atomic_store(&pv.error, error);
        atomic_store_explicit(&pv.state, PMB_IDLE, memory_order_release);
        atomic_fetch_add(&pv.drops, 1);
        preview_wake();
        return false;
    }
    pv.job = job;
    if (atomic_load(&pv.inline_active)) {
        atomic_store_explicit(&pv.state, PMB_READING, memory_order_release);
        preview_process_job();
        atomic_store_explicit(&pv.state, PMB_IDLE, memory_order_release);
    } else {
        atomic_store_explicit(&pv.state, PMB_READY, memory_order_release);
    }
    preview_wake();
    return true;
}

static bool preview_quiesce(void)
{
    if (!live.preview_stopping) {
        portENTER_CRITICAL(&pv.config_mux);
        atomic_store(&pv.running, false);
        preview_epoch_bump();
        atomic_store(&c.live, false);
        atomic_store_explicit(&c.preview_front, -1, memory_order_release);
        portEXIT_CRITICAL(&pv.config_mux);
        live.preview_stop_seq = atomic_fetch_add(&pv.stop_seq, 1) + 1;
        live.preview_stopping = true;
        if (!c.preview_task)
            atomic_store(&pv.stopped_seq, live.preview_stop_seq);
        preview_wake();
    }
    return atomic_load_explicit(&pv.stopped_seq, memory_order_acquire) == live.preview_stop_seq;
}

static esp_err_t camera_return_frame(void)
{
    if (!live.frame_pending)
        return ESP_OK;
    const esp_err_t err = mosaico_camera_return_frame(live.cam, &live.frame);
    if (err == ESP_OK) {
        live.frame_pending = false;
        memset(&live.frame, 0, sizeof(live.frame));
    }
    return err;
}

static esp_err_t return_loans(bool *pending)
{
    *pending = false;
    for (int k = 0; k < 2; k++) {
        if (!live.loans[k].active)
            continue;
        if (!atomic_load_explicit(&live.loans[k].released, memory_order_acquire)) {
            *pending = true;
            continue;
        }
        ESP_RETURN_ON_ERROR(mosaico_camera_return_frame(live.cam, &live.loans[k].frame), TAG, "USB loan QBUF");
        atomic_store_explicit(&live.loans[k].pointer, NULL, memory_order_release);
        live.loans[k].active = false;
    }
    for (int k = 0; k < REAL_POOL; k++)
        *pending |= atomic_load(&live.encoded_loan[k]);
    return ESP_OK;
}

/* Capture owns allocation; USB only clears loan flags. Reserve both native
 * output buffers while detached, before Wi-Fi's renderer can fragment PSRAM.
 * Keep them for the fitted module, including USB mode and local-page teardown. */
static esp_err_t real_storage_release(void)
{
    for (int k = 0; k < REAL_POOL; ++k)
        if (atomic_load(&live.encoded_loan[k]))
            return ESP_ERR_INVALID_STATE;
    for (int k = 0; k < REAL_POOL; ++k) {
        heap_caps_free(live.jpeg[k]);
        live.jpeg[k] = NULL;
        live.jpeg_cap[k] = 0;
    }
    live.jpeg_reserved = false;
    return ESP_OK;
}

static esp_err_t real_storage_reserve(void)
{
    for (int k = 0; k < REAL_POOL; ++k)
        if (atomic_load(&live.encoded_loan[k]))
            return ESP_ERR_INVALID_STATE;
    for (int k = 0; k < REAL_POOL; ++k) {
        if (live.jpeg[k] && live.jpeg_cap[k] >= REAL_JPEG_CAP)
            continue;
        size_t capacity = 0;
        uint8_t *next = usbd_jpeg_alloc(REAL_JPEG_CAP, true, &capacity);
        if (!next)
            return ESP_ERR_NO_MEM;
        heap_caps_free(live.jpeg[k]);
        live.jpeg[k] = next;
        live.jpeg_cap[k] = capacity;
    }
    live.jpeg_reserved = true;
    return ESP_OK;
}

static bool camera_reserves_needed(void)
{
    /* Small UI/network allocations may outlive any mode transition. Keep the
     * large banks for the fitted module, independent of the selected USB mode.
     * Mode exit still stops DMA and returns every frame; removal frees banks. */
    return atomic_load(&c.module);
}

/* Keep every handle and failed QBUF until checked teardown actually succeeds.
 * prepare is called by the detached USB owner after loans have been returned;
 * it must not wait for a withdraw that the same USB owner would need to poll. */
static bool live_stop(void)
{
    live.closing = true;
    bool preview_stopped = preview_quiesce();
    if (!live.withdrawn) {
        if (!atomic_load(&c.preparing))
            usbx_camera_withdraw(0);
        live.withdrawn = true;
    }
    const int64_t now = esp_timer_get_time();
    if (now < live.close_retry_us)
        return false;
    bool pending = false;
    esp_err_t err = camera_return_frame();
    if (err == ESP_OK)
        err = return_loans(&pending);
    if (err == ESP_OK && (pending || !preview_stopped))
        return false;
    if (err == ESP_OK && live.cam) {
        err = mosaico_camera_del(live.cam);
        if (err == ESP_OK)
            live.cam = NULL;
    }
    if (err == ESP_OK)
        err = camera_cpu_release();
    if (err != ESP_OK) {
        atomic_store(&c.error, true);
        live.close_retry_us = now + LIVE_CLOSE_RETRY_US;
        ESP_LOGW(TAG, "Camera close retained resources (%s)", esp_err_to_name(err));
        return false;
    }
    bool keep_jpeg = camera_reserves_needed() && live.caps.pid == 0xda4a && live.jpeg_reserved;
    if (!keep_jpeg)
        (void)real_storage_release(); /* Loan checks above already succeeded. */
    atomic_store(&c.flash, false);
    atomic_store(&c.flash_requested, false);
    live.streaming = live.closing = live.withdrawn = live.preview_stopping = live.idle_withdrawn = false;
    live.capture_generation = 0;
    live.close_retry_us = live.started_us = live.last_frame_us = 0;
    atomic_store(&c.capture_width, 0);
    atomic_store(&c.capture_height, 0);
    atomic_store(&c.raw_buffers_active, 0);
    atomic_store(&c.clock_active, 0);
    return true;
}

static usbx_camera_caps_t usb_caps(const usbd_camera_sensor_caps_t *caps)
{
    usbx_camera_caps_t result = {USBX_CAMERA_SENSOR_NONE, W, H, 1000000, (uint32_t)W * H * 2};
    for (unsigned i = 0; i < caps->count; i++) {
        const usbd_camera_sensor_format_t *f = &caps->formats[i];
        if ((caps->pid == 0x364c || caps->pid == 0x3641) && f->width == 2048 && f->height == 1536 &&
            f->pixel_format == V4L2_PIX_FMT_JPEG)
            result = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_OV3640, 2048, 1536, 1000000, USBD_CAMERA_JPEG_CAPACITY};
        else if (caps->pid == 0xda4a && f->width == 1280 && f->height == 720 && f->pixel_format == V4L2_PIX_FMT_UYVY)
            result = (usbx_camera_caps_t){USBX_CAMERA_SENSOR_SC101IOT, 1280, 720, 666666, REAL_JPEG_CAP};
    }
    return result;
}

static esp_err_t camera_new(bool single)
{
    mosaico_camera_config_t config = MOSAICO_CAMERA_DEFAULT_CONFIG();
    config.slot = MOSAICO_MODULE_MGR_SLOT_LEFT;
    config.width = W;
    config.height = H;
    config.pixel_format = V4L2_PIX_FMT_UYVY;
    config.buffer_count = single ? 1 : 2;
    config.frame_timeout_ms = 1000;
    return mosaico_camera_new(&config, &live.cam);
}

static void camera_source(const usbx_camera_request_t *request, uint32_t *width, uint32_t *height, uint32_t *fourcc)
{
    const usbx_camera_caps_t native = usb_caps(&live.caps);
    const bool vga = !request->committed || (request->width == W && request->height == H);
    *width = vga ? W : native.width;
    *height = vga ? H : native.height;
    *fourcc = !vga && native.sensor == USBX_CAMERA_SENSOR_OV3640 ? V4L2_PIX_FMT_JPEG : V4L2_PIX_FMT_UYVY;
}

static esp_err_t live_start(const usbx_camera_request_t *request)
{
    ESP_RETURN_ON_ERROR(camera_cpu_acquire(), TAG, "camera CPU");
    unsigned clock_divider = atomic_load(&c.clock_requested);
    unsigned phase = atomic_load(&c.phase_requested);
    unsigned rate = atomic_load(&c.rate_requested);
    ESP_RETURN_ON_FALSE(usbd_camera_capture_clock_set(clock_divider), ESP_ERR_INVALID_ARG, TAG, "camera clock");
    ESP_RETURN_ON_FALSE(usbd_camera_capture_sensor_phase_set(phase), ESP_ERR_INVALID_ARG, TAG, "camera phase");
    ESP_RETURN_ON_FALSE(usbd_camera_capture_sensor_rate_set(rate), ESP_ERR_INVALID_ARG, TAG, "camera rate");
    ESP_RETURN_ON_ERROR(camera_new(false), TAG, "camera discovery");
    ESP_RETURN_ON_ERROR(usbd_camera_sensor_probe(live.cam, &live.caps), TAG, "native sensor formats");
    uint32_t width, height, fourcc;
    camera_source(request, &width, &height, &fourcc);
    /* Two raw MMAPs alternate while a 4 KiB discard sink absorbs backpressure.
     * The old one-buffer policy remains a volatile same-boot control. */
    unsigned buffers = fourcc == V4L2_PIX_FMT_UYVY ? atomic_load(&c.raw_buffers_requested) : 2U;
    if (buffers == 1U) {
        ESP_RETURN_ON_ERROR(mosaico_camera_del(live.cam), TAG, "resize raw capture pool");
        live.cam = NULL;
        ESP_RETURN_ON_ERROR(camera_new(true), TAG, "single raw capture buffer");
        ESP_RETURN_ON_ERROR(usbd_camera_sensor_probe(live.cam, &live.caps), TAG, "raw sensor formats");
    }
    atomic_store(&c.raw_buffers_active, buffers);
    bool found = false;
    for (unsigned i = 0; i < live.caps.count; i++) {
        const usbd_camera_sensor_format_t *f = &live.caps.formats[i];
        if (f->width == width && f->height == height && f->pixel_format == fourcc) {
            live.source = *f;
            found = true;
            break;
        }
    }
    ESP_RETURN_ON_FALSE(found, ESP_ERR_NOT_SUPPORTED, TAG, "native camera format unavailable");
    ESP_RETURN_ON_ERROR(usbd_camera_sensor_configure(live.cam, width, height, fourcc,
                                                     fourcc == V4L2_PIX_FMT_JPEG ? USBD_CAMERA_JPEG_CAPACITY : 0),
                        TAG, "native camera format");
    ESP_RETURN_ON_ERROR(mosaico_camera_open(live.cam), TAG, "camera open");
    live.target_w = request->width;
    live.target_h = request->height;
    const unsigned previous_generation = usbd_camera_capture_recovery_generation(LIVE_DVP_CONTROLLER);
    ESP_RETURN_ON_ERROR(mosaico_camera_start_stream(live.cam), TAG, "camera stream");
    const unsigned generation = usbd_camera_capture_recovery_generation(LIVE_DVP_CONTROLLER);
    live.capture_generation = generation != previous_generation ? generation : 0U;
    live.streaming = true;
    atomic_store(&c.clock_active, clock_divider);
    atomic_store(&c.phase_active, phase);
    atomic_store(&c.rate_active, rate);
    ESP_LOGI(TAG, "DVP capture clock PLL120M / %u", clock_divider);
    live.started_us = esp_timer_get_time();
    live.last_frame_us = 0;
    live.preview_budget = (usbd_camera_preview_budget_t){0};
    atomic_store(&c.capture_width, width);
    atomic_store(&c.capture_height, height);
    atomic_store(&c.capture_format, fourcc);
    atomic_store(&c.error, false);
    portENTER_CRITICAL(&pv.config_mux);
    preview_epoch_bump();
    atomic_store(&pv.running, true);
    portEXIT_CRITICAL(&pv.config_mux);
    preview_wake();
    ESP_LOGI(TAG, "Camera %s PID %04x: native %lux%lu %s, PSRAM %u/%u free, largest %u", live.caps.name, live.caps.pid,
             (unsigned long)width, (unsigned long)height,
             fourcc == V4L2_PIX_FMT_JPEG ? "JPEG passthrough" : "UYVY hardware JPEG",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)esp_psram_get_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return ESP_OK;
}

/* A single detached USB worker serializes preparation. Sequence numbers make
 * a late probe harmless after a timeout; no stack pointer crosses task bounds. */
static esp_err_t prepare_camera(void *ctx, usbx_camera_caps_t *out)
{
    (void)ctx;
    if (!out || !c.live_task || !c.prepare_done)
        return ESP_ERR_INVALID_STATE;
    while (xSemaphoreTake(c.prepare_done, 0) == pdTRUE) {
    }
    atomic_store(&c.preparing, true);
    unsigned seq = atomic_fetch_add(&c.prepare_seq, 1) + 1;
    xTaskNotifyGive(c.live_task);
    const int64_t end = esp_timer_get_time() + PREPARE_MS * 1000LL;
    esp_err_t err = ESP_ERR_TIMEOUT;
    while (esp_timer_get_time() < end) {
        if (atomic_load_explicit(&c.prepared_seq, memory_order_acquire) == seq) {
            portENTER_CRITICAL(&c.caps_mux);
            *out = c.prepared_caps;
            c.advertised_caps = *out;
            portEXIT_CRITICAL(&c.caps_mux);
            err = ESP_OK;
            break;
        }
        (void)xSemaphoreTake(c.prepare_done, pdMS_TO_TICKS(25));
    }
    if (err != ESP_OK) {
        portENTER_CRITICAL(&c.caps_mux);
        c.advertised_caps = (usbx_camera_caps_t){0};
        portEXIT_CRITICAL(&c.caps_mux);
    }
    atomic_store(&c.preparing, false);
    return err;
}

static bool prepare_pending(void)
{
    unsigned seq = atomic_load(&c.prepare_seq);
    if (seq == live.handled_prepare)
        return false;
    if (seq != live.pending_prepare) {
        live.pending_prepare = seq;
        live.prepare_phase = 0;
    }
    if (!live.prepare_phase) {
        if (!live_stop())
            return true;
        /* A known SC module must reclaim its large slots before probe/driver
         * metadata can split them. After USB pause, one8KiB allocation was
         * enough to shrink a released HD slot below1843200 bytes. This is
         * only an allocation hint; capabilities are always probed again. */
        if (atomic_load(&c.module) && live.caps.pid == 0xda4a) {
            esp_err_t reserve = usbd_camera_backup_pool_configure((size_t)1280U * 720U * 2U);
            if (reserve == ESP_OK)
                reserve = real_storage_reserve();
            if (reserve != ESP_OK)
                ESP_LOGW(TAG, "Early camera reserve unavailable (%s)", esp_err_to_name(reserve));
        }
        live.probe_module_epoch = atomic_load(&c.module_epoch);
        live.probe_caps = (usbx_camera_caps_t){0};
        memset(&live.caps, 0, sizeof(live.caps));
        if (atomic_load(&c.module)) {
            esp_err_t err = camera_new(false);
            if (err == ESP_OK)
                err = usbd_camera_sensor_probe(live.cam, &live.caps);
            if (err == ESP_OK)
                live.probe_caps = usb_caps(&live.caps);
            else
                ESP_LOGW(TAG, "Native camera probe unavailable (%s)", esp_err_to_name(err));
        }
        /* Retain the probe result while asynchronous preview/driver shutdown
         * acknowledges. Re-entering this function must not probe again. */
        live.prepare_phase = 1;
    }
    if (!live_stop())
        return true;
    /* Reserve before host profiles or preview allocations can split the HD
     * backup into small holes. Keep it until checked module removal. */
    size_t raw_capacity = live.probe_caps.sensor == USBX_CAMERA_SENSOR_SC101IOT
                              ? (size_t)live.probe_caps.width * live.probe_caps.height * 2U : 0;
    esp_err_t pool_error = usbd_camera_backup_pool_configure(raw_capacity);
    if (pool_error == ESP_OK && raw_capacity)
        pool_error = real_storage_reserve();
    if (pool_error != ESP_OK) {
        ESP_LOGW(TAG, "Native camera backup reserve unavailable (%s)", esp_err_to_name(pool_error));
        atomic_store(&c.error, true);
        live.probe_caps = (usbx_camera_caps_t){0};
    } else if (live.probe_caps.sensor != USBX_CAMERA_SENSOR_NONE)
        atomic_store(&c.error, false);
    portENTER_CRITICAL(&c.caps_mux);
    c.prepared_caps = live.probe_caps;
    portEXIT_CRITICAL(&c.caps_mux);
    live.handled_prepare = seq;
    live.prepared_module_epoch = live.probe_module_epoch;
    live.prepare_phase = 0;
    atomic_store_explicit(&c.prepared_seq, seq, memory_order_release);
    xSemaphoreGive(c.prepare_done);
    return true;
}

static void refresh_if_changed(void)
{
    if (!atomic_load(&c.selected) || atomic_load(&c.preparing) || esp_timer_get_time() < live.refresh_us)
        return;
    usbx_camera_caps_t advertised;
    portENTER_CRITICAL(&c.caps_mux);
    advertised = c.advertised_caps;
    portEXIT_CRITICAL(&c.caps_mux);
    usbx_camera_caps_t native = atomic_load(&c.module) ? usb_caps(&live.caps) : (usbx_camera_caps_t){0};
    if (live.prepared_module_epoch != atomic_load(&c.module_epoch) || native.sensor != advertised.sensor ||
        (native.sensor && (native.width != advertised.width || native.height != advertised.height))) {
        /* Selection can precede USB re-enumeration. Failed requests need the
         * same backoff; other modes must never refresh camera descriptors. */
        live.refresh_us = esp_timer_get_time() + 3000000;
        usbx_camera_refresh();
    }
}

static int encoder_buffer(size_t capacity)
{
    for (int k = 0; k < REAL_POOL; k++) {
        bool idle = false;
        if (!atomic_compare_exchange_strong(&live.encoded_loan[k], &idle, true))
            continue;
        if (!live.jpeg[k] || live.jpeg_cap[k] < capacity) {
            size_t got = 0;
            uint8_t *next = usbd_jpeg_alloc(capacity, true, &got);
            if (!next) {
                atomic_store(&live.encoded_loan[k], false);
                return -2;
            }
            heap_caps_free(live.jpeg[k]);
            live.jpeg[k] = next;
            live.jpeg_cap[k] = got;
        }
        return k;
    }
    return -1;
}

static esp_err_t encode_real(const mosaico_camera_frame_t *frame, const usbx_camera_request_t *request)
{
    if (frame->pixel_format != V4L2_PIX_FMT_UYVY)
        return ESP_ERR_NOT_SUPPORTED;
    size_t capacity = frame->width == W && frame->height == H ? JPEG_CAP : REAL_JPEG_CAP;
    int k = encoder_buffer(capacity);
    if (k == -2)
        return ESP_ERR_NO_MEM;
    if (k < 0)
        return ESP_OK;
    size_t n = 0;
    int64_t started = esp_timer_get_time();
    esp_err_t err = usbd_jpeg_encode_yuv422(frame->data, frame->size, frame->width, frame->height, QUALITY,
                                           live.jpeg[k], live.jpeg_cap[k], &n);
    unsigned elapsed = (unsigned)(esp_timer_get_time() - started);
    atomic_store(&c.real_encode_us, elapsed);
    live.encode_us += elapsed;
    ++live.encodes;
    if (elapsed > live.encode_max_us)
        live.encode_max_us = elapsed;
    if (err != ESP_OK) {
        atomic_store(&live.encoded_loan[k], false);
        return err;
    }
    atomic_store(&c.jpeg_bytes, (unsigned)n);
    if (usbx_camera_offer_frame(0, live.jpeg[k], n, live.jpeg_cap[k], request->generation))
        atomic_fetch_add(&c.usb_frames, 1);
    return ESP_OK;
}

static void offer_native(const usbx_camera_request_t *request)
{
    for (int k = 0; k < 2; k++) {
        if (live.loans[k].active)
            continue;
        live.loans[k].frame = live.frame;
        live.loans[k].active = true;
        atomic_store(&live.loans[k].released, false);
        atomic_store_explicit(&live.loans[k].pointer, live.frame.data, memory_order_release);
        live.frame_pending = false;
        atomic_store(&c.jpeg_bytes, (unsigned)live.frame.size);
        if (usbx_camera_offer_frame(0, live.frame.data, live.frame.size, USBD_CAMERA_JPEG_CAPACITY,
                                    request->generation))
            atomic_fetch_add(&c.usb_frames, 1);
        memset(&live.frame, 0, sizeof(live.frame));
        return;
    }
}

static void offer_card(const usbx_camera_request_t *request)
{
    if (!request->committed || esp_timer_get_time() < live.card_us)
        return;
    const uint8_t *data = NULL;
    size_t size = 0;
    if (usbd_camera_card(request->width, request->height, &data, &size))
        (void)usbx_camera_offer_frame(0, data, size, size, request->generation);
    live.card_us = esp_timer_get_time() + 1000000;
}

static void modules_poll(int64_t now)
{
    if (now < live.module_poll_us)
        return;
    live.module_poll_us = now + 1500000;
    mosaico_module_mgr_info_t info;
    if (mosaico_module_mgr_get_info(MOSAICO_MODULE_MGR_SLOT_LEFT, &info) == ESP_OK) {
        module_seen(&info);
        if (info.owner_state == MOSAICO_MODULE_OWNER_FREE) {
            (void)mosaico_module_mgr_request_rescan(MOSAICO_MODULE_MGR_SLOT_LEFT);
        }
    }
}

static void camera_flash_apply(void)
{
    const bool requested = atomic_load(&c.flash_requested);
    if (requested == atomic_load(&c.flash) || !live.cam || !live.streaming)
        return;
    const esp_err_t err = requested ? mosaico_camera_flash_trigger(live.cam) : mosaico_camera_flash_stop(live.cam);
    if (err == ESP_OK)
        atomic_store(&c.flash, requested);
    else {
        atomic_store(&c.flash_requested, atomic_load(&c.flash));
        ESP_LOGW(TAG, "Camera flash unavailable (%s)", esp_err_to_name(err));
    }
}

static bool live_capture_halted(void)
{
    return live.cam && live.streaming &&
           usbd_camera_capture_recovery_halted(LIVE_DVP_CONTROLLER, live.capture_generation);
}

static void live_capture_recover(esp_err_t err)
{
    atomic_store(&c.error, true);
    atomic_store(&c.live, false);
    /* A recent real host read grants one bounded recovery window.
     * Withdraw alone must never renew it for an already closed host. */
    if (usbx_camera_streaming(0))
        live.host_bootstrap_us = esp_timer_get_time() + 8000000;
    ESP_LOGW(TAG, "Camera capture failed (%s); safely reopening", esp_err_to_name(err));
    char trace[384];
    int trace_size = factory_camera_dvp_diagnostics(trace, sizeof(trace));
    if (trace_size > 0 && (size_t)trace_size < sizeof(trace))
        ESP_LOGW(TAG, "DVP capture state: %s", trace);
    (void)live_stop();
    live.retry_us = esp_timer_get_time() + LIVE_RETRY_US;
    /* Re-enter the owner loop after checked preview/USB drain. It reads the
     * current request generation, selection and module/page intent before
     * deciding whether and in which format to start another stream. */
}

static void live_task(void *arg)
{
    (void)arg;
    volatile uint8_t stack_marker = 0;
    atomic_store(&c.capture_rtc_stack, esp_ptr_in_rtc_dram_fast((const void *)&stack_marker));
    atomic_store(&c.capture_core, xPortGetCoreID());
    for (;;) {
        const int64_t now = esp_timer_get_time();
        modules_poll(now);
        if (prepare_pending()) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            continue;
        }
        if (live.closing) {
            (void)live_stop();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            continue;
        }
        usbx_camera_request_t request = {0};
        usbx_camera_get_request(0, &request);
        if (request.committed && request.commit_id != live.host_commit) {
            live.host_commit = request.commit_id;
            live.host_bootstrap_us = now + 8000000;
        }
        bool host = request.committed && (usbx_camera_streaming(0) || now < live.host_bootstrap_us);
        bool local = atomic_load(&c.page_open);
        bool wanted = atomic_load(&c.selected) && atomic_load(&c.module) && (host || local);
        if (!wanted) {
            if (live.cam || live.streaming)
                (void)live_stop();
            if (!camera_reserves_needed()) {
                if (!live.cam && !live.closing)
                    (void)real_storage_release();
                (void)usbd_camera_backup_pool_configure(0);
            }
            if (!atomic_load(&c.module))
                offer_card(&request);
            refresh_if_changed();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
            continue;
        }
        if (!live.streaming) {
            if (now < live.retry_us) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
                continue;
            }
            esp_err_t err = live_start(&request);
            if (err != ESP_OK) {
                atomic_store(&c.error, true);
                ESP_LOGW(TAG, "Native camera unavailable (%s); retrying", esp_err_to_name(err));
                (void)live_stop();
                live.retry_us = esp_timer_get_time() + LIVE_RETRY_US;
            } else
                refresh_if_changed();
            continue;
        }
        uint32_t desired_w, desired_h, desired_fourcc;
        camera_source(&request, &desired_w, &desired_h, &desired_fourcc);
        if (live.source.width != desired_w || live.source.height != desired_h ||
            live.source.pixel_format != desired_fourcc ||
            atomic_load(&c.clock_active) != atomic_load(&c.clock_requested) ||
            atomic_load(&c.phase_active) != atomic_load(&c.phase_requested) ||
            atomic_load(&c.rate_active) != atomic_load(&c.rate_requested) ||
            (desired_fourcc == V4L2_PIX_FMT_UYVY &&
             atomic_load(&c.raw_buffers_active) != atomic_load(&c.raw_buffers_requested))) {
            (void)live_stop();
            continue;
        }
        camera_flash_apply();
        if (host)
            live.idle_withdrawn = false;
        if (!host && local && !live.idle_withdrawn && (live.loans[0].active || live.loans[1].active)) {
            /* A stopped PC may retain cur + sending indefinitely. Give those
             * MMAPs back without restarting the local capture or extending its
             * COMMIT bootstrap; only the USB owner clears its references. */
            usbx_camera_withdraw(0);
            live.idle_withdrawn = true;
        }
        bool pending = false;
        esp_err_t err = return_loans(&pending);
        if (err != ESP_OK) {
            (void)live_stop();
            continue;
        }
        /* A confirmed halt cannot produce another frame. Do not spend a
         * second in DQBUF or wait for the generic three-second stall gate.
         * A halt occurring inside an already blocked DQBUF can still cost
         * that first timeout; the error path below observes it immediately. */
        if (live_capture_halted()) {
            live_capture_recover(ESP_ERR_INVALID_SIZE);
            continue;
        }
        /* The two MMAP frames may be the newest USB picture and one in flight.
         * Never block DQBUF for a second while waiting for their completions. */
        if (live.loans[0].active && live.loans[1].active) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
            continue;
        }
        int64_t get_started = esp_timer_get_time();
        err = mosaico_camera_get_frame(live.cam, &live.frame);
        unsigned get_us = (unsigned)(esp_timer_get_time() - get_started);
        atomic_store(&c.get_us, get_us);
        live.get_us += get_us;
        ++live.gets;
        bool received = err == ESP_OK;
        if (received) {
            live.frame_pending = true;
            if (live.frame.width != live.source.width || live.frame.height != live.source.height ||
                live.frame.pixel_format != live.source.pixel_format)
                err = ESP_ERR_INVALID_RESPONSE;
            if (err == ESP_OK && live.frame.pixel_format == V4L2_PIX_FMT_JPEG)
                err = usbd_camera_jpeg_preview_validate(live.frame.data, live.frame.size, live.frame.width,
                                                        live.frame.height);
            /* Save metadata before offer_native transfers/clears live.frame.
             * USB callbacks only mark releases; this capture task cannot QBUF
             * the MMAP until after the optional bounded private copy completes. */
            mosaico_camera_frame_t preview_frame = live.frame;
            uint32_t captured_ms = (uint32_t)(esp_timer_get_time() / 1000);
            bool native = live.frame.width == request.width && live.frame.height == request.height;
            bool seed = !host && local && request.committed && !live.loans[0].active && !live.loans[1].active;
            if (err == ESP_OK && (host || seed) && native && live.frame.pixel_format == V4L2_PIX_FMT_JPEG) {
                offer_native(&request);
                /* One clean retained frame lets a paused reader resume under
                 * the same COMMIT; the second MMAP remains free for local use. */
                if (seed)
                    live.idle_withdrawn = true;
            }
            unsigned preview_mode = atomic_load(&pv.mode_requested);
            bool scalar_preview = preview_mode == 1U || preview_mode == 2U;
            unsigned period = 200U;
            if (atomic_load(&c.analysis_mode) == PCM_PREVIEW &&
                preview_frame.pixel_format == V4L2_PIX_FMT_UYVY && (preview_mode == 0U || preview_mode == 8U))
                period = preview_mode == 8U ? 125U : 100U;
            (void)usbd_camera_preview_period(&live.preview_budget, period);
            bool preview_due = local && usbd_camera_preview_due(&live.preview_budget, captured_ms, host);
            if (err == ESP_OK && preview_due && scalar_preview && preview_submit(&preview_frame, captured_ms))
                usbd_camera_preview_admitted(&live.preview_budget, captured_ms, host);
            if (err == ESP_OK && host && native && preview_frame.pixel_format == V4L2_PIX_FMT_UYVY) {
                size_t packed = 0;
                if (!usbd_camera_compact_uyvy((uint8_t *)preview_frame.data, preview_frame.size,
                                              preview_frame.width, preview_frame.height,
                                              preview_frame.bytes_per_line, &packed))
                    err = ESP_ERR_INVALID_SIZE;
                else {
                    preview_frame.size = packed;
                    preview_frame.bytes_per_line = preview_frame.width * 2U;
                    err = encode_real(&preview_frame, &request);
                }
            }
            /* The host JPEG is already offered. Only a bounded row copy may
             * follow; the other core owns conversion/recognition completely. */
            if (err == ESP_OK && preview_due && !scalar_preview && preview_submit(&preview_frame, captured_ms))
                usbd_camera_preview_admitted(&live.preview_budget, captured_ms, host);
            esp_err_t released = camera_return_frame();
            if (released != ESP_OK)
                err = released;
        }
        if (err != ESP_OK) {
            const int64_t last = live.last_frame_us ? live.last_frame_us : live.started_us;
            if (!live_capture_halted() && !live.frame_pending &&
                (!received || err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_INVALID_SIZE) &&
                (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_RESPONSE || err == ESP_ERR_INVALID_SIZE) &&
                esp_timer_get_time() - last < LIVE_STALL_US)
                continue;
            /* A skipped frame keeps the last usable picture unless the
             * current stream has confirmed HALT or the fault is sustained. */
            live_capture_recover(err);
            continue;
        }
        live.last_frame_us = esp_timer_get_time();
        if (atomic_exchange(&c.timing_requested, false)) {
            uint32_t values[10];
            esp_err_t error = usbd_camera_sensor_timing(live.cam, values);
            portENTER_CRITICAL(&c.caps_mux);
            memcpy(c.timing_values, values, sizeof(values));
            c.timing_error = error;
            ++c.timing_sequence;
            portEXIT_CRITICAL(&c.caps_mux);
        }
        ++live.frames;
        atomic_fetch_add(&c.capture_frames, 1);
        atomic_store(&c.error, false);
        if (live.last_frame_us - live.log_us >= LOG_MS * 1000LL) {
            ESP_LOGI(TAG, "Camera %ux%u: %lu captures, get %lu us, JPEG %lu/%lu us avg/max, copy %u us, preview %u us, USB %u, PSRAM %u, internal %u",
                     (unsigned)live.source.width, (unsigned)live.source.height, (unsigned long)live.frames,
                     (unsigned long)(live.gets ? live.get_us / live.gets : 0),
                     (unsigned long)(live.encodes ? live.encode_us / live.encodes : 0),
                     (unsigned long)live.encode_max_us, atomic_load(&pv.copy_us), atomic_load(&pv.process_us),
                     atomic_load(&c.usb_frames),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            live.frames = live.gets = live.encodes = live.encode_max_us = 0;
            live.get_us = live.encode_us = 0;
            live.log_us = live.last_frame_us;
        }
    }
}

esp_err_t usbd_cam_init(usbd_sign_t sign)
{
    atomic_store(&c.sign, (int)sign);
    ESP_RETURN_ON_ERROR(usbd_jpeg_init(), TAG, "jpeg");
    /* Sign storage is absent until its USB function is requested. */
    c.prepare_done = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(c.prepare_done, ESP_ERR_NO_MEM, TAG, "camera preparation semaphore");
    usbx_camera_set_done(on_done, NULL);
    start_detection();
    ESP_RETURN_ON_FALSE(camera_internal_task(cam_task, "usbd_cam", TASK_STACK, TASK_PRIO, PREVIEW_CORE, &c.task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    atomic_store(&c.analysis_mode, PCM_PREVIEW);
    preview_init();
    if (xTaskCreatePinnedToCoreWithCaps(preview_task, "usbd_preview", PREVIEW_TASK_STACK, NULL, TASK_PRIO - 2,
                            &c.preview_task, PREVIEW_CORE,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&pv.error, ESP_ERR_NO_MEM);
        ESP_LOGW(TAG, "asynchronous local preview unavailable");
    }
    if (camera_internal_task(live_task, "usbd_cam1", 10240, TASK_PRIO + 1, CAPTURE_CORE, &c.live_task) != pdPASS) {
        preview_init_failed();
        atomic_store(&c.error, true);
        ESP_LOGW(TAG, "CAM 1 live path unavailable");
    }
    usbx_camera_set_prepare(prepare_camera, NULL);
    return ESP_OK;
}
