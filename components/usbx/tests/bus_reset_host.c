// SPDX-License-Identifier: Apache-2.0
// Real app hook/worker, pinned queue/reset/class and FIFO statements. No USB IO.
#include "usbx_priv.h"
#include "device/dcd.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include "audio_device_patched.c"

static atomic_uint checks;
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr, "FAIL line%d: %s\n", __LINE__, #x); exit(1); } } while (0)
static _Thread_local bool native_isr;
static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t schedule_mux = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t schedule_cond = PTHREAD_COND_INITIALIZER;
static atomic_bool writer_paused, codec_paused, release_writer, release_codec;
static atomic_bool writer_in_flight, reset_lock_entered, event_enqueued, event_finished;
static atomic_uint class_resets, fifo_clears;
static enum { DIRECT, PAUSE_WRITER, PAUSE_CODEC } scenario;
static struct {
    bool enabled, suspended, mic_active, spk_active, mic_local_mute, mic_host_mute, new_play;
    uint32_t mic_epoch;
    int spk_size;
    void *mic, *mic_task;
    struct { unsigned mic_blocks, mic_lost; } log;
} a;

static void wait_flag(atomic_bool *flag)
{
    struct timespec end;
    CHECK(!clock_gettime(CLOCK_REALTIME, &end)); end.tv_sec += 3;
    CHECK(!pthread_mutex_lock(&schedule_mux));
    while (!atomic_load(flag)) CHECK(!pthread_cond_timedwait(&schedule_cond, &schedule_mux, &end));
    CHECK(!pthread_mutex_unlock(&schedule_mux));
}
static void set_flag(atomic_bool *flag)
{
    CHECK(!pthread_mutex_lock(&schedule_mux)); atomic_store(flag, true);
    CHECK(!pthread_cond_broadcast(&schedule_cond)); CHECK(!pthread_mutex_unlock(&schedule_mux));
}
static void app_lock(pthread_mutex_t *mux)
{
    if (native_isr) set_flag(&reset_lock_entered);
    CHECK(!pthread_mutex_lock(mux));
}
static void app_unlock(pthread_mutex_t *mux) { CHECK(!pthread_mutex_unlock(mux)); }
#define portENTER_CRITICAL_SAFE(mux) app_lock(mux)
#define portEXIT_CRITICAL_SAFE(mux) app_unlock(mux)
#define pdTRUE 1
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(x) (x)
#define ESP_CODEC_DEV_OK 0
#define MIC_CHUNK (96 * UAC_FRAME_SZ_TX)
#define ESP_LOGI(...) ((void)0)
static void notify(void *task) { (void)task; }
static unsigned ulTaskNotifyTake(unsigned clear, unsigned timeout)
{
    CHECK(clear == pdTRUE && timeout == portMAX_DELAY); pthread_exit(NULL); return 0;
}
static void vTaskDelay(unsigned ticks) { (void)ticks; CHECK(false && "unexpected codec failure"); }
static int esp_codec_dev_read(void *codec, void *buffer, int size)
{
    static _Thread_local unsigned reads;
    CHECK(codec == (void *)1 && size == MIC_CHUNK);
    if (reads++) { pthread_exit(NULL); }
    if (scenario == PAUSE_CODEC) { set_flag(&codec_paused); wait_flag(&release_codec); }
    memset(buffer, 0x6b, (size_t)size); return ESP_CODEC_DEV_OK;
}
uint8_t usbx_desc_audio_itf(void) { return 0; }
static unsigned display_resets, video_resets;
void usbx_display_reset(void) { ++display_resets; }
void usbx_video_reset(void) { ++video_resets; }
void usbx_video_suspend(bool suspended) { (void)suspended; }
void usbx_hid_bus_reset(void) {}
void usbx_storage_bus_reset(void) {}

// These are observer points in a TEST COPY of the real FIFO implementation.
// The copy/publish/clear statements and class implementation are unchanged.
void native_fifo_before_publish(tu_fifo_t *fifo)
{
    if (fifo != &_audiod_fct[0].ep_in_ff || scenario != PAUSE_WRITER) return;
    atomic_store(&writer_in_flight, true); set_flag(&writer_paused);
    wait_flag(&release_writer); atomic_store(&writer_in_flight, false);
}
void native_fifo_before_clear(tu_fifo_t *fifo)
{
    if (fifo != &_audiod_fct[0].ep_in_ff) return;
    if (atomic_load(&writer_in_flight)) {
        fprintf(stderr, "FAIL_CLASS_CLEAR_WHILE_MIC_WRITER\n"); exit(21);
    }
    atomic_fetch_add(&fifo_clears, 1);
}

#include "app_functions.inc"

// Pinned configuration_reset -> driver.reset -> actual audiod_reset.
static struct { uint8_t speed, itf2drv[8], ep2drv[16][2]; } _usbd_dev;
#define TOTAL_DRIVER_COUNT 1
static usbd_class_driver_t const *get_driver(uint8_t i)
{
    static usbd_class_driver_t const driver = {.reset = audiod_reset};
    CHECK(i == 0); return &driver;
}
#include "usbd_reset.inc"

static dcd_event_t saved_event;
static osal_queue_t _usbd_q;
static bool native_queue_send(osal_queue_t q, dcd_event_t const *event, bool in_isr)
{
    (void)q; CHECK(in_isr == native_isr);
    saved_event = *event; set_flag(&event_enqueued); return true;
}
#include "queue_event.inc"
#undef TU_LOG_USBD
#define TU_LOG_USBD(...) ((void)0)
static void consume_reset(void)
{
    CHECK(atomic_load(&event_enqueued));
    dcd_event_t event = saved_event;
    atomic_fetch_add(&class_resets, 1);
    switch (event.event_id) {
#include "bus_reset_case.inc"
        default: CHECK(false);
    }
}
static void post_reset(void)
{
    CHECK(native_isr);
    dcd_event_t const event = {.rhport = BOARD_TUD_RHPORT, .event_id = DCD_EVENT_BUS_RESET,
                              .bus_reset = {.speed = TUSB_SPEED_HIGH}};
    CHECK(queue_event(&event, true));
    // The genuine same-core USB task can first consume this after IRQ return.
    native_isr = false; consume_reset(); set_flag(&event_finished);
}
static void *reset_thread(void *unused) { (void)unused; native_isr = true; post_reset(); return NULL; }
static void *mic_thread(void *unused) { (void)unused; mic_task(NULL); return NULL; }
static uint8_t dummy_descriptor = 1;
static void prepare(unsigned epoch)
{
    memset(&a, 0, sizeof(a)); a.enabled = a.mic_active = a.spk_active = true;
    a.mic_epoch = epoch; a.spk_size = 192; a.mic = (void *)1;
    scenario = DIRECT; native_isr = false;
    atomic_store(&writer_paused, false); atomic_store(&codec_paused, false);
    atomic_store(&release_writer, false); atomic_store(&release_codec, false);
    atomic_store(&writer_in_flight, false); atomic_store(&reset_lock_entered, false);
    atomic_store(&event_enqueued, false); atomic_store(&event_finished, false);
    atomic_store(&class_resets, 0); atomic_store(&fifo_clears, 0);
    audiod_init(); _audiod_fct[0].p_desc = &dummy_descriptor;
    CHECK(tud_audio_n_get_ep_in_ff(0) == &_audiod_fct[0].ep_in_ff);
}
static void scope(void)
{
    prepare(100);
    const uint32_t noops[] = {DCD_EVENT_UNPLUGGED, DCD_EVENT_SUSPEND, DCD_EVENT_RESUME,
                             DCD_EVENT_XFER_COMPLETE, DCD_EVENT_SETUP_RECEIVED};
    for (unsigned i = 0; i < sizeof(noops)/sizeof(noops[0]); ++i) {
        for (unsigned isr = 0; isr < 2; ++isr) {
            native_isr = isr; tud_event_hook_cb(BOARD_TUD_RHPORT, noops[i], isr);
            CHECK(a.mic_epoch == 100 && a.mic_active && a.spk_active && a.spk_size == 192);
        }
    }
    for (unsigned isr = 0; isr < 2; ++isr) {
        native_isr = isr; tud_event_hook_cb((uint8_t)(BOARD_TUD_RHPORT+1), DCD_EVENT_BUS_RESET, isr);
        CHECK(a.mic_epoch == 100 && a.mic_active && a.spk_active && a.spk_size == 192);
    }
    native_isr = true; tud_event_hook_cb(BOARD_TUD_RHPORT, DCD_EVENT_BUS_RESET, true);
    CHECK(a.enabled && !a.mic_active && !a.spk_active && !a.spk_size && a.mic_epoch == 101);
    CHECK(!atomic_load(&fifo_clears) && !atomic_load(&class_resets));
    native_isr = false;
}
static void paused_writer(void)
{
    prepare(200); scenario = PAUSE_WRITER;
    pthread_t worker, irq;
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); wait_flag(&writer_paused);
    CHECK(!pthread_create(&irq, NULL, reset_thread, NULL)); wait_flag(&event_enqueued);
    wait_flag(&reset_lock_entered);
    CHECK(!atomic_load(&class_resets) && !atomic_load(&fifo_clears));
    set_flag(&release_writer); CHECK(!pthread_join(irq, NULL)); CHECK(!pthread_join(worker, NULL));
    CHECK(atomic_load(&class_resets) == 1 && atomic_load(&fifo_clears) == 1);
    CHECK(a.log.mic_blocks == 1 && a.mic_epoch == 201 && !a.mic_active);
    CHECK(tu_fifo_count(&_audiod_fct[0].ep_in_ff) == 0 && !_audiod_fct[0].p_desc);
    CHECK(_usbd_dev.speed == TUSB_SPEED_HIGH);
}
static void paused_codec(unsigned epoch, bool reopen)
{
    prepare(epoch); scenario = PAUSE_CODEC;
    pthread_t worker;
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); wait_flag(&codec_paused);
    native_isr = true; post_reset();
    CHECK(!a.mic_active && a.mic_epoch == epoch + 1u);
    CHECK(!a.log.mic_blocks && tu_fifo_count(&_audiod_fct[0].ep_in_ff) == 0);
    unsigned count = 0;
    if (reopen) {
        _audiod_fct[0].p_desc = &dummy_descriptor;
        tusb_control_request_t const request = {.wIndex = 2, .wValue = 1};
        CHECK(app_tud_audio_set_itf_cb(0, &request));
        count = tu_fifo_count(&_audiod_fct[0].ep_in_ff);
        CHECK(count == tu_fifo_depth(&_audiod_fct[0].ep_in_ff)/2 && a.mic_active);
        CHECK(a.mic_epoch == epoch + 2u);
    }
    set_flag(&release_codec); CHECK(!pthread_join(worker, NULL));
    if (a.log.mic_blocks || tu_fifo_count(&_audiod_fct[0].ep_in_ff) != count) {
        fprintf(stderr, "FAIL_OLD_CODEC_CHUNK_ENTERED_NEW_SESSION\n"); exit(22);
    }
    CHECK(!a.log.mic_blocks && !a.log.mic_lost);
}
static void normal_writer(void)
{
    prepare(10); pthread_t worker;
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); CHECK(!pthread_join(worker, NULL));
    CHECK(a.log.mic_blocks == 1 && tu_fifo_count(&_audiod_fct[0].ep_in_ff) == MIC_CHUNK);
    uint8_t copied[MIC_CHUNK]; CHECK(tu_fifo_read_n(&_audiod_fct[0].ep_in_ff, copied, MIC_CHUNK) == MIC_CHUNK);
    for (unsigned i = 0; i < MIC_CHUNK; ++i) CHECK(copied[i] == 0x6b);
}
static void suspend_resume(void)
{
    prepare(500);
    _audiod_fct[0].ep_in_alt = _audiod_fct[0].ep_out_alt = 1;
    tud_suspend_cb(false);
    CHECK(a.spk_active && a.mic_active && "suspend must preserve selected audio alternate settings");
    CHECK(_audiod_fct[0].ep_in_alt == 1 && _audiod_fct[0].ep_out_alt == 1);
    CHECK(!display_resets && !video_resets && "suspend must preserve partial transports");
    CHECK(!a.spk_size);
    pthread_t worker;
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); CHECK(!pthread_join(worker, NULL));
    CHECK(!a.log.mic_blocks && "microphone worker must pause during suspend");
    tud_resume_cb();
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); CHECK(!pthread_join(worker, NULL));
    CHECK(a.log.mic_blocks == 1 && "microphone must restart without another SET_INTERFACE");

    prepare(600); scenario = PAUSE_CODEC;
    CHECK(!pthread_create(&worker, NULL, mic_thread, NULL)); wait_flag(&codec_paused);
    tud_suspend_cb(false); tud_resume_cb();
    CHECK(a.mic_active && a.spk_active);
    set_flag(&release_codec); CHECK(!pthread_join(worker, NULL));
    CHECK(!a.log.mic_blocks && "codec read spanning suspend/resume must be discarded");
}
int main(void)
{
    normal_writer(); paused_writer(); scope();
    paused_codec(300, false); paused_codec(400, true); paused_codec(UINT32_MAX, true);
    suspend_resume();
    printf("PASS %u actual reset-hook/class-FIFO/writer/codec-epoch checks\n", atomic_load(&checks)); return 0;
}
