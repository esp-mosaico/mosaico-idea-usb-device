// SPDX-License-Identifier: Apache-2.0
// UAC1 AUDIO and UAC2 DISPLAY on the ES8311 codec. Adapted from esp-iot-solution's
// usb_device_uac (Apache-2.0): the OUT ISR copies 1 ms of host audio and wakes
// the speaker task. Differences: the mic task moves each I2S DMA buffer (2 ms)
// straight into the TinyUSB FIFO, because TinyUSB sizes IN packets from the
// FIFO level and 10 ms blocks made the rate macOS saw jump every block; tasks
// persist while the owner rebuilds TinyUSB across mode switches, ISR wakeups use
// the FromISR API, and the speaker task computes the 24-band spectrum the
// AUDIO page shows.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bsp/esp_mosaico.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usbx_priv.h"
#include "usbx_audio_control.h"

static const char *TAG = "usbx_audio";

#define SPK_BYTES_PER_MS ((UAC_SAMPLE_RATE / 1000) * UAC_FRAME_SZ_RX)
/* I2S DMA in 2 ms buffers: a speaker write blocks for at most one buffer
 * while the OUT FIFO fills behind it; 16 ms queued each way. */
#define DMA_FRAMES 96
#define DMA_BUFS 8
#define MIC_CHUNK (DMA_FRAMES * UAC_FRAME_SZ_TX)
#define NEW_PLAY_GAP_US (100 * 1000)
#define PLAYING_HOLD_US (300 * 1000)
/* Raise the stock microphone's quiet capture before ADC quantization.
 * 36 dB adds 12 dB over the old setting without scaling USB PCM. */
#define MIC_GAIN_DB 36
#define FFT_N 512
#define LOG_EVERY_US (5 * 1000 * 1000)
#define TASK_STACK 4096
/* Above lwIP's TCP/IP task (18), which can run on this core: a late audio
 * task is an audible gap. Both tasks use well under 10 % of a core. */
#define TASK_PRIO 19

typedef struct {
    uint32_t packets, rx_bytes, written, errors;
    int peak, step;
    uint32_t crossings, jumps;
    uint16_t out_min, out_max, in_min, in_max;
    uint32_t mic_blocks, mic_lost, in_empty;
} audio_log_t;

static struct {
    bool ready;
    uint32_t mic_epoch;
    volatile bool enabled, suspended;
    esp_codec_dev_handle_t spk, mic;
    SemaphoreHandle_t codec_mux;
    TaskHandle_t spk_task, mic_task;

    volatile bool spk_active, mic_active, new_play;
    volatile bool spk_local_mute, mic_local_mute, host_mute, mic_host_mute;
    volatile uint8_t volume;
    usbx_audio_control_t control;
    volatile int64_t last_rx_us;

    /* touched from the ISR: internal RAM only (cache may be off) */
    uint8_t spk_buf[SPK_BYTES_PER_MS];
    int spk_size; /* protected by s_mux, together with spk_buf */

    /* spectrum (speaker task only, bands read by the UI) */
    float ring[FFT_N];
    int ring_n;
    uint8_t bands[USBX_BANDS];

    /* stream counters, logged every LOG_EVERY_US by the USB task */
    audio_log_t log; /* every writer and snapshot uses s_mux */
    int64_t log_t0;
} a;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* DFT bins (N = 512 at 48 kHz, 93.75 Hz apart) spread roughly logarithmically
 * from 94 Hz to 12 kHz. */
static const uint8_t k_bins[USBX_BANDS] = {1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 17,
                                           20, 24, 28, 33, 39, 46, 55, 65, 77, 91, 108, 128};

static void notify(TaskHandle_t t)
{
    if (!t) {
        return;
    }
    if (xPortInIsrContext()) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(t, &woken);
        if (woken) {
            portYIELD_FROM_ISR();
        }
    } else {
        xTaskNotifyGive(t);
    }
}

static void apply_spk_mute(void)
{
    if (!a.codec_mux) {
        return;
    }
    xSemaphoreTake(a.codec_mux, portMAX_DELAY);
    if (a.spk) {
        esp_codec_dev_set_out_mute(a.spk, a.spk_local_mute || a.host_mute);
    }
    xSemaphoreGive(a.codec_mux);
}

/* ---- spectrum ------------------------------------------------------------- */
static float k_goertzel_coeff[USBX_BANDS];
static bool k_goertzel_ready;

static void init_goertzel(void)
{
    if (k_goertzel_ready) {
        return;
    }
    for (int b = 0; b < USBX_BANDS; b++) {
        k_goertzel_coeff[b] = 2.f * cosf(2.f * (float)M_PI * k_bins[b] / FFT_N);
    }
    k_goertzel_ready = true;
}

static void analyse(const int16_t *pcm, int frames)
{
    init_goertzel();
    for (int i = 0; i < frames; i++) {
        a.ring[a.ring_n++] = (pcm[2 * i] + pcm[2 * i + 1]) * (0.5f / 32768.f);
        if (a.ring_n < FFT_N) {
            continue;
        }
        a.ring_n = 0;
        for (int b = 0; b < USBX_BANDS; b++) {
            float coeff = k_goertzel_coeff[b];
            float s1 = 0, s2 = 0;
            for (int n = 0; n < FFT_N; n++) {
                float s0 = a.ring[n] + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            float power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
            /* 0 dB = full-scale sine (amplitude N/2 in this bin) */
            float db = 10.f * log10f(power / (FFT_N * FFT_N / 4.f) + 1e-12f);
            int level = (int)((db + 54.f) / 6.f);
            level = level < 0 ? 0 : level > 7 ? 7 : level;
            int prev = a.bands[b];
            a.bands[b] = (uint8_t)(level >= prev ? level : prev - 1);
        }
    }
}

/* The producer can run in the DCD ISR or a deferred USB context. The same
 * cross-core lock covers publication, consumption and lifecycle clearing. */
static int speaker_take_chunk(void *local)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    int n = a.spk_size;
    if (n > 0) {
        memcpy(local, a.spk_buf, (size_t)n);
    }
    a.spk_size = 0;
    portEXIT_CRITICAL_SAFE(&s_mux);
    return n;
}

static void speaker_log_commit(const audio_log_t *delta)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    a.log.written += delta->written;
    a.log.errors += delta->errors;
    a.log.crossings += delta->crossings;
    a.log.jumps += delta->jumps;
    if (delta->peak > a.log.peak) {
        a.log.peak = delta->peak;
    }
    if (delta->step > a.log.step) {
        a.log.step = delta->step;
    }
    portEXIT_CRITICAL_SAFE(&s_mux);
}

static void audio_log_snapshot(audio_log_t *snapshot, int64_t now)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    *snapshot = a.log;
    a.log = (audio_log_t){.out_min = UINT16_MAX, .in_min = UINT16_MAX};
    a.log_t0 = now;
    portEXIT_CRITICAL_SAFE(&s_mux);
}

/* ---- tasks ------------------------------------------------------------------- */
static void spk_task(void *arg)
{
    static int16_t local[SPK_BYTES_PER_MS / 2];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int n = speaker_take_chunk(local);
        if (n <= 0 || !a.enabled || a.suspended) {
            continue;
        }
        audio_log_t delta = {0};
        if (a.spk) {
            if (esp_codec_dev_write(a.spk, local, n) == ESP_CODEC_DEV_OK)
            {
                delta.written += (uint32_t)n;
            } else {
                delta.errors++;
            }
        }
        static int16_t prev, prev2;
        for (int i = 0; i < n / 2; i += UAC_SPK_CHANNELS) {
            int16_t v = local[i];
            if (abs(v) > delta.peak) {
                delta.peak = abs(v);
            }
            if ((v >= 0) != (prev >= 0)) {
                delta.crossings++;
            }
            if (abs(v - prev) > delta.step) {
                delta.step = abs(v - prev);
            }
            /* a test tone bends by at most A*w^2 per sample (about 50 for a
             * 1 kHz tone at -21 dBFS); a skipped or repeated sample bends ~10x more */
            if (abs(v - 2 * prev + prev2) > 300) {
                delta.jumps++;
            }
            prev2 = prev;
            prev = v;
        }
        speaker_log_commit(&delta);
        analyse(local, n / UAC_FRAME_SZ_RX);
    }
}

static void mic_task(void *arg)
{
    static uint8_t chunk[MIC_CHUNK];
    for (;;) {
        portENTER_CRITICAL_SAFE(&s_mux);
        bool active = a.enabled && a.mic_active && a.mic && !a.suspended;
        uint32_t epoch = a.mic_epoch;
        portEXIT_CRITICAL_SAFE(&s_mux);
        if (!active) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        /* paced by the codec clock: each read waits for one DMA buffer */
        if (esp_codec_dev_read(a.mic, chunk, sizeof(chunk)) != ESP_CODEC_DEV_OK)
        {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (a.mic_local_mute || a.mic_host_mute) {
            memset(chunk, 0, sizeof(chunk));
        }
        portENTER_CRITICAL_SAFE(&s_mux);
        // A codec read can finish after mode shutdown. Check the same gate
        // under the lifecycle lock BEFORE touching any TinyUSB FIFO state.
        if (a.enabled && a.mic_active && epoch == a.mic_epoch && !a.suspended) {
            tu_fifo_t *ff = tud_audio_n_get_ep_in_ff(0);
            if (ff && tu_fifo_remaining(ff) >= sizeof(chunk)) {
                tud_audio_n_write(0, chunk, sizeof(chunk));
                a.log.mic_blocks++;
            } else {
                a.log.mic_lost++;
            }
        }
        portEXIT_CRITICAL_SAFE(&s_mux);
    }
}

/* ---- lifecycle ------------------------------------------------------------ */
/* Not bsp_audio_codec_*_init(): the BSP runs I2S from the 40 MHz XTAL, which
 * can only approximate the 12.288 MHz MCLK with a fractional divider, and the
 * ES8311 DAC clocked from that pin plays a smeared, wobbling tone. APLL gives
 * an exact MCLK. One ES8311 handle serves both directions. */
static esp_codec_dev_handle_t new_codec(void)
{
    ESP_RETURN_ON_FALSE(bsp_power_set_vcc_3v3(true) == ESP_OK && bsp_power_set_codec_3v3(true) == ESP_OK &&
                        bsp_i2c_init() == ESP_OK, NULL, TAG, "codec power or I2C");
    vTaskDelay(pdMS_TO_TICKS(10));

    i2s_chan_handle_t tx = NULL, rx = NULL;
    bool tx_en = false, rx_en = false;
    const audio_codec_data_if_t *data_if = NULL;
    const audio_codec_ctrl_if_t *ctrl_if = NULL;
    const audio_codec_gpio_if_t *gpio_if = NULL;
    const audio_codec_if_t *codec_if = NULL;
    esp_codec_dev_handle_t codec = NULL;
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.auto_clear = true;
    chan.dma_desc_num = DMA_BUFS;
    chan.dma_frame_num = DMA_FRAMES;
    if (i2s_new_channel(&chan, &tx, &rx) != ESP_OK) {
        ESP_LOGE(TAG, "I2S channels");
        return NULL;
    }
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(UAC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BSP_AUDIO_I2S_MCLK,
            .bclk = BSP_AUDIO_I2S_SCLK,
            .ws = BSP_AUDIO_I2S_LRCLK,
            .dout = BSP_AUDIO_I2S_SDOUT,
            .din = BSP_AUDIO_I2S_DSIN,
        },
    };
    std.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    if (i2s_channel_init_std_mode(tx, &std) != ESP_OK || i2s_channel_init_std_mode(rx, &std) != ESP_OK) {
        ESP_LOGE(TAG, "I2S setup");
        goto fail;
    }
    if (i2s_channel_enable(tx) != ESP_OK) {
        ESP_LOGE(TAG, "I2S tx enable");
        goto fail;
    }
    tx_en = true;
    if (i2s_channel_enable(rx) != ESP_OK) {
        ESP_LOGE(TAG, "I2S rx enable");
        goto fail;
    }
    rx_en = true;

    audio_codec_i2s_cfg_t data_cfg = {.port = I2S_NUM_0, .rx_handle = rx, .tx_handle = tx, .clk_src = I2S_CLK_SRC_APLL};
    data_if = audio_codec_new_i2s_data(&data_cfg);
    audio_codec_i2c_cfg_t i2c_cfg = {.addr = BSP_AUDIO_CODEC_I2C_ADDR, .bus_handle = bsp_i2c_get_handle()};
    ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    gpio_if = audio_codec_new_gpio();
    if (!data_if || !ctrl_if || !gpio_if) {
        ESP_LOGE(TAG, "codec interfaces");
        goto fail;
    }
    es8311_codec_cfg_t es8311 = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = BSP_AUDIO_PA_CTRL,
        .use_mclk = true,
        .hw_gain = {.pa_voltage = 5.0f, .codec_dac_voltage = 3.3f},
        .no_dac_ref = true,
    };
    codec_if = es8311_codec_new(&es8311);
    if (!codec_if) {
        ESP_LOGE(TAG, "ES8311");
        goto fail;
    }
    esp_codec_dev_cfg_t dev = {.dev_type = ESP_CODEC_DEV_TYPE_IN_OUT, .codec_if = codec_if, .data_if = data_if};
    codec = esp_codec_dev_new(&dev);
    esp_codec_dev_sample_info_t info = {
        .sample_rate = UAC_SAMPLE_RATE,
        .channel = 2,
        .bits_per_sample = UAC_BYTES_PER_SAMPLE * 8,
    };
    if (!codec || esp_codec_dev_open(codec, &info) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "codec open");
        goto fail;
    }
    return codec;

fail:
    if (codec) esp_codec_dev_delete(codec);
    if (codec_if) audio_codec_delete_codec_if(codec_if);
    if (gpio_if) audio_codec_delete_gpio_if(gpio_if);
    if (ctrl_if) audio_codec_delete_ctrl_if(ctrl_if);
    if (data_if) audio_codec_delete_data_if(data_if);
    if (rx_en) i2s_channel_disable(rx);
    if (tx_en) i2s_channel_disable(tx);
    if (rx) i2s_del_channel(rx);
    if (tx) i2s_del_channel(tx);
    return NULL;
}

esp_err_t usbx_audio_init(void)
{
    a.volume = 100;
    a.log.out_min = a.log.in_min = UINT16_MAX;
    a.log_t0 = esp_timer_get_time();
    a.codec_mux = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(a.codec_mux, ESP_ERR_NO_MEM, TAG, "codec mutex");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(spk_task, "usbx_spk", TASK_STACK, NULL, TASK_PRIO, &a.spk_task, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "speaker task");
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(mic_task, "usbx_mic", TASK_STACK, NULL, TASK_PRIO, &a.mic_task, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "mic task");
    return ESP_OK;
}

void usbx_audio_init_abort(void)
{
    /* No mode has been selected, so both workers are disabled and no codec
     * has been opened. This is not a runtime audio shutdown path. */
    if (a.mic_task) vTaskDelete(a.mic_task);
    if (a.spk_task) vTaskDelete(a.spk_task);
    a.mic_task = a.spk_task = NULL;
    if (a.codec_mux) vSemaphoreDelete(a.codec_mux);
    a.codec_mux = NULL;
}

static void open_codecs_once(void)
{
    if (a.ready || !a.codec_mux) {
        return;
    }
    esp_codec_dev_handle_t codec = new_codec();
    if (!codec) {
        ESP_LOGE(TAG, "codec unavailable");
        return;
    }
    xSemaphoreTake(a.codec_mux, portMAX_DELAY);
    a.spk = a.mic = codec;
    a.ready = true;
    esp_codec_dev_set_out_vol(a.spk, a.volume);
    if (esp_codec_dev_set_in_gain(a.mic, MIC_GAIN_DB) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "mic gain not set");
    } else {
        ESP_LOGI(TAG, "microphone analog gain %d dB", MIC_GAIN_DB);
    }
    esp_codec_dev_set_out_mute(a.spk, a.spk_local_mute || a.host_mute);
    xSemaphoreGive(a.codec_mux);
}

void usbx_audio_enable(bool on)
{
    if (on) {
        open_codecs_once();
    }
    portENTER_CRITICAL_SAFE(&s_mux);
    ++a.mic_epoch;
    a.spk_active = a.mic_active = false;
    a.spk_size = 0;
    a.enabled = on;
    a.suspended = false;
    portEXIT_CRITICAL_SAFE(&s_mux);
    memset(a.bands, 0, sizeof(a.bands));
}

void usbx_audio_bus_reset(void)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    ++a.mic_epoch;
    a.spk_active = a.mic_active = false;
    a.spk_size = 0;
    a.suspended = false;
    portEXIT_CRITICAL_SAFE(&s_mux);
}

void usbx_audio_suspend(bool suspended)
{
    portENTER_CRITICAL_SAFE(&s_mux);
    /* Also reject a codec read that spans an entire suspend/resume cycle. */
    ++a.mic_epoch;
    a.suspended = suspended;
    a.spk_size = 0;
    a.new_play = true;
    portEXIT_CRITICAL_SAFE(&s_mux);
    if (!suspended) notify(a.mic_task);
}

void usbx_audio_state(usbx_state_t *out)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL_SAFE(&s_mux);
    out->playing = a.enabled && !a.suspended && a.spk_active && now - a.last_rx_us < PLAYING_HOLD_US;
    out->mic_open = a.enabled && !a.suspended && a.mic_active;
    portEXIT_CRITICAL_SAFE(&s_mux);
    out->volume = a.volume;
    out->host_muted = a.host_mute;
    if (out->playing) {
        memcpy(out->bands, a.bands, sizeof(a.bands));
    } else {
        memset(out->bands, 0, sizeof(out->bands));
    }
}

void usbx_audio_poll(void)
{
    int64_t now = esp_timer_get_time();
    if (now - a.log_t0 < LOG_EVERY_US) {
        return;
    }
    int ms = (int)((now - a.log_t0) / 1000);
    audio_log_t log;
    audio_log_snapshot(&log, now);
    if (log.packets || log.written || log.errors) {
        ESP_LOGI(TAG, "speaker: %lu packets (%lu bytes) in %d ms, codec took %lu bytes (%lu errors), peak %d, "
                 "FIFO %u bytes", (unsigned long)log.packets, (unsigned long)log.rx_bytes, ms,
                 (unsigned long)log.written, (unsigned long)log.errors, log.peak,
                 (unsigned)tud_audio_n_available(0));
        ESP_LOGI(TAG, "speaker left channel: %lu zero crossings, largest sample step %d, %lu jumps; "
                 "OUT FIFO %u..%u of %u bytes", (unsigned long)log.crossings, log.step,
                 (unsigned long)log.jumps, log.out_min, log.out_max, (unsigned)CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ);
    }
    if (log.mic_blocks || log.mic_lost || log.in_empty) {
        ESP_LOGI(TAG, "microphone: %lu chunks of %d ms in %d ms, %lu dropped on a full FIFO; "
                 "IN FIFO %u..%u of %u bytes, %lu empty packets", (unsigned long)log.mic_blocks,
                 DMA_FRAMES * 1000 / UAC_SAMPLE_RATE, ms, (unsigned long)log.mic_lost, log.in_min,
                 log.in_max, (unsigned)CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ, (unsigned long)log.in_empty);
    }
}

void usbx_audio_local_mute(bool mic, bool muted)
{
    if (mic) {
        a.mic_local_mute = muted;
    } else {
        a.spk_local_mute = muted;
        apply_spk_mute();
    }
}

/* ---- mode-specific class requests --------------------------------------- */
bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    if (g_usbx_desc_mode == USBX_AUDIO)
        return usbx_audio_control_get(rhport, request, &a.control, usbx_desc_audio_itf());
    if (g_usbx_desc_mode == USBX_DISPLAY)
        return usbx_audio2_control_get(rhport, request, &a.control, usbx_desc_audio_itf());
    return false;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buffer)
{
    (void)rhport;
    bool accepted = g_usbx_desc_mode == USBX_AUDIO
                        ? usbx_audio_control_set(request, buffer, &a.control, usbx_desc_audio_itf())
                        : g_usbx_desc_mode == USBX_DISPLAY
                              ? usbx_audio2_control_set(request, buffer, &a.control, usbx_desc_audio_itf()) : false;
    if (!accepted)
        return false;
    a.host_mute = a.control.speaker_mute != 0;
    a.mic_host_mute = a.control.microphone_mute != 0;
    _Static_assert((int)UAC_ENTITY_SPK_FEATURE_UNIT == (int)UAC2_ENTITY_SPK_FEATURE_UNIT &&
                   (int)AUDIO10_FU_CTRL_MUTE == (int)AUDIO_FU_CTRL_MUTE &&
                   (int)AUDIO10_FU_CTRL_VOLUME == (int)AUDIO_FU_CTRL_VOLUME,
                   "UAC1 and UAC2 speaker feature control identifiers must match");
    uint8_t entity = tu_u16_high(tu_le16toh(request->wIndex));
    uint8_t selector = tu_u16_high(tu_le16toh(request->wValue));
    if (entity == UAC_ENTITY_SPK_FEATURE_UNIT && selector == AUDIO10_FU_CTRL_MUTE) {
        apply_spk_mute();
    } else if (entity == UAC_ENTITY_SPK_FEATURE_UNIT && selector == AUDIO10_FU_CTRL_VOLUME) {
        int db = a.control.speaker_db / 256;
        int pct = (db - USBX_AUDIO_VOLUME_MIN_DB) * 100 / -USBX_AUDIO_VOLUME_MIN_DB;
        a.volume = (uint8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
        if (a.codec_mux) {
            xSemaphoreTake(a.codec_mux, portMAX_DELAY);
            if (a.spk)
                esp_codec_dev_set_out_vol(a.spk, a.volume);
            xSemaphoreGive(a.codec_mux);
        }
    }
    return true;
}

bool tud_audio_get_req_ep_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    if (g_usbx_desc_mode != USBX_AUDIO)
        return false;
    return usbx_audio_rate_get(rhport, request,
                              USBX_AUDIO_EP_OUT, USBX_AUDIO_EP_IN);
}

bool tud_audio_set_req_ep_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buffer)
{
    (void)rhport;
    if (g_usbx_desc_mode != USBX_AUDIO)
        return false;
    return usbx_audio_rate_set(request, buffer,
                              USBX_AUDIO_EP_OUT, USBX_AUDIO_EP_IN);
}

bool tud_audio_set_itf_close_ep_cb(uint8_t rhport, tusb_control_request_t const *p)
{
    (void)rhport;
    uint8_t itf = tu_u16_low(tu_le16toh(p->wIndex)), alt = tu_u16_low(tu_le16toh(p->wValue));
    uint8_t base = usbx_desc_audio_itf();
    portENTER_CRITICAL_SAFE(&s_mux);
    if (alt == 0 && itf == base + 1) {
        a.spk_active = false;
        a.spk_size = 0;
    }
    if (alt == 0 && itf == base + 2) {
        ++a.mic_epoch;
        a.mic_active = false;
    }
    portEXIT_CRITICAL_SAFE(&s_mux);
    return true;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p)
{
    (void)rhport;
    uint8_t itf = tu_u16_low(tu_le16toh(p->wIndex)), alt = tu_u16_low(tu_le16toh(p->wValue));
    uint8_t base = usbx_desc_audio_itf();
    if (alt == 0) {
        return true;
    }
    if (itf == base + 1) {
        portENTER_CRITICAL_SAFE(&s_mux);
        a.spk_size = 0;
        a.new_play = true;
        a.spk_active = true;
        portEXIT_CRITICAL_SAFE(&s_mux);
        ESP_LOGI(TAG, "speaker stream opened");
    } else if (itf == base + 2) {
        /* Prefill to the flow-control setpoint so the host does not get a burst
         * of zero-length packets while the FIFO climbs (component behaviour). */
        portENTER_CRITICAL_SAFE(&s_mux);
        ++a.mic_epoch;
        a.mic_active = false;
        tu_fifo_t *ff = tud_audio_get_ep_in_ff();
        if (ff) {
            static const uint8_t zeros[64];
            uint16_t target = tu_fifo_depth(ff) / 2;
            uint16_t have = tu_fifo_count(ff);
            uint16_t want = target > have ? (uint16_t)(target - have) : 0;
            while (want > 0) {
                uint16_t chunk = want > sizeof(zeros) ? (uint16_t)sizeof(zeros) : want;
                if (tud_audio_write(zeros, chunk) != chunk) {
                    break;
                }
                want -= chunk;
            }
        }
        a.mic_active = true;
        portEXIT_CRITICAL_SAFE(&s_mux);
        notify(a.mic_task);
        ESP_LOGI(TAG, "microphone stream opened");
    }
    return true;
}

void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t *fb)
{
    (void)func_id;
    (void)alt_itf;
    fb->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
    fb->sample_freq = UAC_SAMPLE_RATE;
}

bool tud_audio_rx_done_isr(uint8_t rhport, uint16_t n_bytes_received, uint8_t func_id, uint8_t ep_out,
                           uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)n_bytes_received;
    (void)ep_out;
    (void)cur_alt_setting;
    int64_t now = esp_timer_get_time();
    bool wake = false;
    portENTER_CRITICAL_SAFE(&s_mux);
    if (!a.enabled || a.suspended) {
        portEXIT_CRITICAL_SAFE(&s_mux);
        return true;
    }
    a.log.packets++;
    a.log.rx_bytes += n_bytes_received;
    if (now - a.last_rx_us > NEW_PLAY_GAP_US) {
        /* A new stream: drop stale data and buffer half the FIFO first. */
        a.new_play = true;
        tud_audio_n_clear_ep_out_ff(func_id);
    }
    a.last_rx_us = now;
    uint16_t level = tud_audio_n_available(func_id);
    if (level > a.log.out_max) {
        a.log.out_max = level;
    }
    if (level < a.log.out_min) {
        a.log.out_min = level;
    }
    if (a.new_play) {
        if (tud_audio_n_available(func_id) < CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ / 2) {
            portEXIT_CRITICAL_SAFE(&s_mux);
            return true;
        }
        a.new_play = false;
    }
    if (a.spk_size == 0 && tud_audio_n_available(func_id) >= SPK_BYTES_PER_MS) {
        /* Hand over 1 ms at a time: what stays in the FIFO is the backlog the
         * feedback endpoint holds at half the FIFO, which keeps the host at
         * the codec's rate. Taking more would leave the FIFO near empty, the
         * host would be told to speed up, and the surplus would overwrite
         * queued audio. Keep this one-ms handoff for both AUDIO and DISPLAY
         * regardless of their USB service intervals. */
        a.spk_size = tud_audio_n_read(func_id, a.spk_buf, SPK_BYTES_PER_MS);
        wake = a.spk_size > 0;
    }
    portEXIT_CRITICAL_SAFE(&s_mux);
    if (wake) {
        notify(a.spk_task);
    }
    return true;
}

bool tud_audio_tx_done_isr(uint8_t rhport, uint16_t n_bytes_sent, uint8_t func_id, uint8_t ep_in,
                           uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)n_bytes_sent;
    (void)ep_in;
    (void)cur_alt_setting;
    portENTER_CRITICAL_SAFE(&s_mux);
    if (!a.enabled || a.suspended) {
        portEXIT_CRITICAL_SAFE(&s_mux);
        return true;
    }
    tu_fifo_t *ff = tud_audio_n_get_ep_in_ff(func_id);
    uint16_t level = tu_fifo_count(ff);
    if (level > a.log.in_max) {
        a.log.in_max = level;
    }
    if (level < a.log.in_min) {
        a.log.in_min = level;
    }
    if (n_bytes_sent == 0) {
        a.log.in_empty++;
    }
    portEXIT_CRITICAL_SAFE(&s_mux);
    return true;
}
