// SPDX-License-Identifier: Apache-2.0
// Compile exact production callbacks/tasks, with deterministic scheduling hooks.
#include <assert.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define UAC_SAMPLE_RATE 48000
#define UAC_FRAME_SZ_RX 4
#define UAC_FRAME_SZ_TX 4
#define UAC_SPK_CHANNELS 2
#define USBX_BANDS 24
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ 3920
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ 3920
#define ESP_CODEC_DEV_OK 0
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(x) (x)
typedef void *esp_codec_dev_handle_t;
typedef void *TaskHandle_t;
typedef int BaseType_t;
typedef int usbx_audio_control_t;
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
static _Thread_local bool in_isr;
static _Thread_local unsigned lock_depth, notify_calls, read_calls;
static _Thread_local jmp_buf task_end;
static _Thread_local bool actor_thread;
static atomic_bool actor_attempt, actor_done, paused, release_pause;
static int schedule_mode;
static unsigned failures, checks;
static const char *test_name;
static bool slow_locked, fifo_write_unlocked;

static int xPortInIsrContext(void) { return in_isr; }
static void lock_audio(portMUX_TYPE *mux)
{
    if (actor_thread) atomic_store(&actor_attempt,true);
    pthread_mutex_lock(mux);lock_depth++;
}
static void unlock_audio(portMUX_TYPE *mux) { lock_depth--;pthread_mutex_unlock(mux); }
#define taskENTER_CRITICAL(mux) lock_audio(mux)
#define taskEXIT_CRITICAL(mux) unlock_audio(mux)
#define portENTER_CRITICAL_SAFE(mux) lock_audio(mux)
#define portEXIT_CRITICAL_SAFE(mux) unlock_audio(mux)
#define portYIELD_FROM_ISR() ((void)0)
static void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *woken) { (void)task;*woken=0;assert(!lock_depth); }
static void xTaskNotifyGive(TaskHandle_t task) { (void)task;assert(!lock_depth); }
static uint32_t ulTaskNotifyTake(int clear,uint32_t wait)
{ (void)clear;(void)wait;if (++notify_calls>1)longjmp(task_end,1);return 1; }
static void vTaskDelay(unsigned ticks) { (void)ticks; }
static atomic_llong now_us;
static int64_t esp_timer_get_time(void) { return atomic_load(&now_us); }
static void wait_flag(atomic_bool *flag)
{
    struct timespec start,current;clock_gettime(CLOCK_MONOTONIC,&start);
    while (!atomic_load(flag)) {
        sched_yield();clock_gettime(CLOCK_MONOTONIC,&current);
        if (current.tv_sec-start.tv_sec>3) { fprintf(stderr,"FAIL scheduling timeout %s\n",test_name);abort(); }
    }
}
static void native_after_size_load(int n)
{
    if (schedule_mode==1 && n==0) { atomic_store(&paused,true);wait_flag(&release_pause); }
}
static void native_after_snapshot_copy(void)
{
    if (schedule_mode==2) { atomic_store(&paused,true);wait_flag(&release_pause); }
}
static const char *TAG="native-runtime";
static void native_log(const char *,const char *,...);
#define ESP_LOGI(...) native_log(__VA_ARGS__)
#include "runtime_state.inc"

static uint8_t fifo_data[8192];
static unsigned fifo_size, fifo_at;
typedef struct { uint16_t count; } tu_fifo_t;
static tu_fifo_t input_fifo;
static uint16_t tud_audio_n_available(uint8_t id) { (void)id;return (uint16_t)(fifo_size-fifo_at); }
static uint16_t tud_audio_n_read(uint8_t id,void *dest,uint16_t size)
{
    (void)id;
    if (size>fifo_size-fifo_at)size=(uint16_t)(fifo_size-fifo_at);
    memcpy(dest,fifo_data+fifo_at,size);fifo_at+=size;return size;
}
static void tud_audio_n_clear_ep_out_ff(uint8_t id) { (void)id;fifo_at=fifo_size; }
static tu_fifo_t *tud_audio_n_get_ep_in_ff(uint8_t id) { (void)id;return &input_fifo; }
static unsigned tu_fifo_remaining(tu_fifo_t *fifo) { return 3920-fifo->count; }
static uint16_t tu_fifo_count(tu_fifo_t *fifo) { return fifo->count; }
static unsigned tud_audio_n_write(uint8_t id,const void *p,unsigned size)
{ (void)id;(void)p;if(!lock_depth)fifo_write_unlocked=true;input_fifo.count+=(uint16_t)size;return size; }
static int codec_calls;
static uint8_t codec_data[192];
static int esp_codec_dev_write(void *codec,const void *pcm,int size)
{ (void)codec;if(lock_depth)slow_locked=true;assert(size<=192);memcpy(codec_data,pcm,(size_t)size);codec_calls++;return 0; }
static int esp_codec_dev_read(void *codec,void *pcm,int size)
{ (void)codec;if (++read_calls>1)longjmp(task_end,1);if(lock_depth)slow_locked=true;memset(pcm,0,(size_t)size);return 0; }
static void analyse(const int16_t *pcm,int frames) { (void)pcm;(void)frames;if(lock_depth)slow_locked=true; }
#include "runtime_functions.inc"
#include "runtime_access.inc"

static void spk_once(void)
{ notify_calls=0;if (!setjmp(task_end))spk_task(NULL); }
static void mic_once(void)
{ read_calls=notify_calls=0;if (!setjmp(task_end))mic_task(NULL); }
static void reset(void)
{
    memset(&a,0,sizeof(a));a.enabled=true;a.mic_active=true;a.spk=a.mic=(void *)1;a.spk_task=(void *)2;
    LOG(out_min)=LOG(in_min)=UINT16_MAX;
    atomic_store(&now_us,10000000);a.last_rx_us=atomic_load(&now_us);
    fifo_at=0;fifo_size=192;for(unsigned i=0;i<fifo_size;i++)fifo_data[i]=(uint8_t)(i^0x5a);
    input_fifo.count=800;codec_calls=0;slow_locked=fifo_write_unlocked=false;schedule_mode=0;
    atomic_store(&paused,false);atomic_store(&release_pause,false);
    atomic_store(&actor_attempt,false);atomic_store(&actor_done,false);
}
#define CHECK(condition,...) do { checks++;if(!(condition)){failures++;fprintf(stderr,"FAIL %s: ",test_name);fprintf(stderr,__VA_ARGS__);fputc('\n',stderr);} } while(0)
static void *consumer(void *unused) { (void)unused;spk_once();return NULL; }
static void *producer(void *unused)
{
    (void)unused;actor_thread=true;in_isr=true;
    tud_audio_rx_done_isr(0,192,0,1,1);atomic_store(&actor_done,true);return NULL;
}
static void wait_actor_progress(void)
{
    while (!atomic_load(&actor_attempt) && !atomic_load(&actor_done))sched_yield();
}
static void mailbox_interleave(void)
{
    test_name="mailbox zero-load publication survives consumer clear";reset();schedule_mode=1;
    pthread_t worker,isr;
    pthread_create(&worker,NULL,consumer,NULL);wait_flag(&paused);
    pthread_create(&isr,NULL,producer,NULL);wait_actor_progress();
    atomic_store(&release_pause,true);pthread_join(worker,NULL);pthread_join(isr,NULL);schedule_mode=0;
    CHECK(a.spk_size==192,"fresh publication lost, size=%d",a.spk_size);
    CHECK(!memcmp(a.spk_buf,fifo_data,192),"published PCM corrupted");
    spk_once();CHECK(codec_calls==1,"fresh PCM consumed %d times",codec_calls);
    CHECK(!memcmp(codec_data,fifo_data,192),"codec PCM differs from published1ms");
    spk_once();CHECK(codec_calls==1,"empty mailbox repeated old PCM");
}
static void mailbox_busy_and_context(void)
{
    test_name="mailbox full keeps FIFO and exact192B data";reset();
    uint8_t expected[192];memcpy(expected,fifo_data,192);
    in_isr=true;tud_audio_rx_done_isr(0,192,0,1,1);in_isr=false;
    CHECK(a.spk_size==192,"publisher failed");
    fifo_size=384;memset(fifo_data+192,0x6b,192);
    in_isr=true;tud_audio_rx_done_isr(0,192,0,1,1);in_isr=false;
    CHECK(a.spk_size==192 && fifo_at==192,"full mailbox overwrote/overconsumed FIFO");
    CHECK(!memcmp(a.spk_buf,expected,192),"full mailbox overwritten");
    spk_once();tud_audio_rx_done_isr(0,192,0,1,1);spk_once();
    CHECK(codec_calls==2,"second deferred-context PCM not delivered");
    CHECK(!slow_locked,"codec/DFT executed under spinlock");
}
static void audio_suspend_resume(void)
{
    test_name="audio workers pause and resume without SET_INTERFACE";reset();
    a.spk_active=true;a.spk_size=192;
    usbx_audio_suspend(true);
    CHECK(a.enabled && a.spk_active && a.mic_active && a.suspended && !a.spk_size,
          "suspend changed negotiation or retained stale speaker PCM");
    unsigned input=input_fifo.count;
    tud_audio_rx_done_isr(0,192,0,1,1);tud_audio_tx_done_isr(0,0,0,0x81,1);
    spk_once();mic_once();
    CHECK(!codec_calls && !read_calls && !a.spk_size && !fifo_at && input_fifo.count==input,
          "suspended worker/callback touched codec or FIFO");
    CHECK(!LOG(packets) && !LOG(in_empty),"suspended callbacks changed stream counters");
    usbx_audio_suspend(false);
    CHECK(!a.suspended && a.spk_active && a.mic_active,"resume lost the selected alternate settings");
    fifo_size=1960;
    tud_audio_rx_done_isr(0,192,0,1,1);spk_once();mic_once();
    CHECK(codec_calls==1 && LOG(mic_blocks)==1 && input_fifo.count==input+MIC_CHUNK,
          "audio did not resume from existing alternate settings");
    CHECK(!slow_locked && !fifo_write_unlocked,"resume changed worker lock ordering");
}

typedef struct { unsigned long packets,rx,written,errors; } speaker_line;
typedef struct { unsigned long crossings,jumps;int step;unsigned out_min,out_max; } detail_line;
typedef struct { unsigned long blocks,lost,empty;unsigned in_min,in_max; } mic_line;
static speaker_line speakers[16];static detail_line details[16];static mic_line microphones[16];
static unsigned speaker_lines,detail_lines,mic_lines;
static bool inject_log, injected;
static void clear_logs(void) { speaker_lines=detail_lines=mic_lines=0;inject_log=injected=false; }
static void inject_while_logging(void)
{
    in_isr=true;tud_audio_rx_done_isr(0,192,0,1,1);tud_audio_tx_done_isr(0,0,0,0x81,1);in_isr=false;
    spk_once();mic_once();
}
static void native_log(const char *tag,const char *format,...)
{
    (void)tag;
    if(lock_depth)slow_locked=true;
    va_list args;va_start(args,format);
    if (!strncmp(format,"speaker:",8)) {
        speaker_line *s=&speakers[speaker_lines++];
        s->packets=va_arg(args,unsigned long);s->rx=va_arg(args,unsigned long);(void)va_arg(args,int);
        s->written=va_arg(args,unsigned long);s->errors=va_arg(args,unsigned long);
        (void)va_arg(args,int);(void)va_arg(args,unsigned);
        if(inject_log&&!injected&&!lock_depth){injected=true;inject_while_logging();}
    } else if (!strncmp(format,"speaker left",12)) {
        detail_line *d=&details[detail_lines++];d->crossings=va_arg(args,unsigned long);d->step=va_arg(args,int);
        d->jumps=va_arg(args,unsigned long);d->out_min=va_arg(args,int);d->out_max=va_arg(args,int);(void)va_arg(args,unsigned);
    } else if (!strncmp(format,"microphone:",11)) {
        mic_line *m=&microphones[mic_lines++];m->blocks=va_arg(args,unsigned long);
        (void)va_arg(args,int);(void)va_arg(args,int);m->lost=va_arg(args,unsigned long);
        m->in_min=va_arg(args,int);m->in_max=va_arg(args,int);(void)va_arg(args,unsigned);m->empty=va_arg(args,unsigned long);
    }
    va_end(args);
}
static void log_during_increment(void)
{
    test_name="log increments survive slow print and next snapshot exactly once";reset();clear_logs();
    LOG(packets)=10;LOG(rx_bytes)=1920;LOG(written)=1920;LOG(errors)=1;
    LOG(peak)=123;LOG(crossings)=5;LOG(step)=60;LOG(jumps)=2;
    LOG(out_min)=300;LOG(out_max)=400;LOG(in_min)=900;LOG(in_max)=1200;
    LOG(mic_blocks)=4;LOG(mic_lost)=2;LOG(in_empty)=3;
    a.spk_size=192;memset(a.spk_buf,0x12,192);inject_log=true;
    usbx_audio_poll();
    CHECK(speaker_lines==1 && speakers[0].packets==10 && speakers[0].written==1920,"first speaker snapshot mixed increments");
    CHECK(detail_lines==1 && details[0].crossings==5 && details[0].jumps==2 && details[0].out_min==300,"detail window mixed live data");
    CHECK(mic_lines==1 && microphones[0].blocks==4 && microphones[0].empty==3 && microphones[0].in_min==900,"microphone window mixed live data");
    CHECK(LOG(packets)==1 && LOG(rx_bytes)==192 && LOG(written)==192,"post-print counters lost: packets=%u RX=%u written=%u",(unsigned)LOG(packets),(unsigned)LOG(rx_bytes),(unsigned)LOG(written));
    CHECK(LOG(mic_blocks)==1 && LOG(in_empty)==1,"post-print mic increments lost");
    atomic_fetch_add(&now_us,LOG_EVERY_US);usbx_audio_poll();
    CHECK(speaker_lines==2 && speakers[1].packets==1 && speakers[1].rx==192 && speakers[1].written==192,"next speaker interval lost/doubled increments");
    CHECK(mic_lines==2 && microphones[1].blocks==1 && microphones[1].empty==1,"next microphone interval lost/doubled increments");
    CHECK(LOG(packets)==0 && LOG(written)==0 && LOG(mic_blocks)==0 && LOG(in_empty)==0,"snapshot failed to clear copied deltas");
    atomic_fetch_add(&now_us,LOG_EVERY_US);usbx_audio_poll();
    CHECK(speaker_lines==2 && mic_lines==2,"third interval repeated already reported data");
    CHECK(!slow_locked,"slow LOG/codec/DFT ran in critical section");
}
#ifdef HAS_LOG_SNAPSHOT
static int actor_kind;
static void *poller(void *unused) { (void)unused;usbx_audio_poll();return NULL; }
static void *counter_actor(void *unused)
{
    (void)unused;actor_thread=true;
    if(actor_kind==0){in_isr=true;tud_audio_rx_done_isr(0,192,0,1,1);}
    else if(actor_kind==1){in_isr=true;tud_audio_tx_done_isr(0,0,0,0x81,1);}
    else if(actor_kind==2){audio_log_t delta={.written=192,.errors=1,.crossings=2,.jumps=3,.peak=77,.step=88};speaker_log_commit(&delta);}
    else mic_once();
    atomic_store(&actor_done,true);return NULL;
}
static void counter_snapshot_interleave(void)
{
    for(actor_kind=0;actor_kind<4;actor_kind++) {
        const char *names[]={"RX writer participates in snapshot lock","TX writer participates in snapshot lock",
                             "speaker writer participates in snapshot lock","mic writer participates in snapshot lock"};
        test_name=names[actor_kind];reset();clear_logs();LOG(packets)=10;LOG(rx_bytes)=1920;
        a.spk_size=192;schedule_mode=2;
        pthread_t log_task,writer;
        pthread_create(&log_task,NULL,poller,NULL);wait_flag(&paused);
        pthread_create(&writer,NULL,counter_actor,NULL);wait_actor_progress();
        atomic_store(&release_pause,true);pthread_join(log_task,NULL);pthread_join(writer,NULL);schedule_mode=0;
        if(actor_kind==0)CHECK(LOG(packets)==1 && LOG(rx_bytes)==192,"RX increment lost inside snapshot/reset");
        if(actor_kind==1)CHECK(LOG(in_empty)==1,"TX increment lost inside snapshot/reset");
        if(actor_kind==2)CHECK(LOG(written)==192 && LOG(errors)==1 && LOG(crossings)==2 && LOG(jumps)==3 && LOG(peak)==77 && LOG(step)==88,"worker delta lost inside snapshot/reset");
        if(actor_kind==3)CHECK(LOG(mic_blocks)==1,"mic increment lost inside snapshot/reset");
        CHECK(!slow_locked,"LOG held snapshot lock");
        CHECK(!fifo_write_unlocked,"microphone FIFO write was outside its short critical section");
    }
}
#endif
int main(void)
{
    mailbox_interleave();mailbox_busy_and_context();log_during_increment();
#ifdef HAS_LOG_SNAPSHOT
    counter_snapshot_interleave();
#endif
    audio_suspend_resume();
    printf("%s %u checks, %u failures\n",failures?"FAIL":"PASS",checks,failures);
    return failures?1:0;
}
