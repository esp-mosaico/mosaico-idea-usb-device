#!/usr/bin/env python3
"""Keep S31 camera PSRAM DMA nodes aligned to complete data bursts."""
import argparse
import hashlib
import os
from pathlib import Path

PINNED_SHA256 = '7ccd9ab0b96e1a935849066d89e4c345ebf0be6f33808924e7c720b0b045f15d'
ORIGINAL = '    dma->ext_mem_align = align_info.ext_enc_mem_alignment;'
REPLACEMENT = ORIGINAL + '''
#if CONFIG_IDF_TARGET_ESP32S31
    /* Unencrypted PSRAM still needs complete RX bursts at node boundaries.
     * The generic GDMA alignment can be one byte with ECC disabled. */
    dma->ext_mem_align = MAX(dma->ext_mem_align, transfer_config.max_data_burst_size);
    dma->int_mem_align = MAX(dma->int_mem_align, transfer_config.max_data_burst_size);
#endif'''
BURST_ORIGINAL = '    ESP_GOTO_ON_ERROR(gdma_config_transfer(dma->dma_chan, &transfer_config), fail1, TAG, "set trans ability failed");'
BURST_REPLACEMENT = '''#if CONFIG_IDF_TARGET_ESP32S31
    /* A cache line is an allocation constraint, not a camera FIFO burst size. */
    transfer_config.max_data_burst_size = MIN(transfer_config.max_data_burst_size, 32U);
#endif
''' + BURST_ORIGINAL + '''
#if CONFIG_IDF_TARGET_ESP32S31
    /* Use single descriptor reads on S31. Payload bursts stay at 32 bytes;
     * descriptor bursts can strand read responses during frame teardown. */
    int descriptor_group, descriptor_channel;
    ESP_GOTO_ON_ERROR(gdma_get_group_channel_id(dma->dma_chan, &descriptor_group, &descriptor_channel),
                      fail1, TAG, "get descriptor channel failed");
    ESP_GOTO_ON_FALSE(descriptor_group == GDMA_LL_AXI_GROUP_START_ID && descriptor_channel >= 0 && descriptor_channel < 3,
                      ESP_ERR_INVALID_STATE, fail1, TAG, "invalid descriptor channel");
    axi_dma_ll_rx_enable_descriptor_burst(AXI_DMA_LL_GET_HW(0), descriptor_channel, false);
    alignment_size = MAX(alignment_size, 32U);
#endif'''
START_ORIGINAL = '    size_t buffer_alignment = gdma_get_buffer_alignment_constraint(dma->dma_chan, buffer);'
START_REPLACEMENT = START_ORIGINAL + '''
#if CONFIG_IDF_TARGET_ESP32S31
    if (esp_ptr_external_ram(buffer)) {
        buffer_alignment = MAX(buffer_alignment, dma->ext_mem_align);
    }
#endif'''
DESC_ORIGINAL = '''#if CONFIG_SPIRAM
#define DVP_GDMA_DESC_ALLOC_CAPS        (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)'''
DESC_REPLACEMENT = '''#if CONFIG_SPIRAM && !CONFIG_IDF_TARGET_ESP32S31
#define DVP_GDMA_DESC_ALLOC_CAPS        (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA)'''
CONTROLLER_SHA256 = '55f2752f88cc6feff1db201ce8a14b42b514731015f1bf88e3aeb9856176600a'
TAIL_ORIGINAL = 'dma->frame_tail = heap_caps_aligned_alloc(MAX(dma->int_mem_align, 1), ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);'
TAIL_REPLACEMENT = '''/* Keep payload and EOF padding on the same AXI memory slave. */
        dma->frame_tail = heap_caps_aligned_alloc(MAX(dma->ext_mem_align, 64), ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA | MALLOC_CAP_CACHE_ALIGNED);'''
CLOCK_SHA256 = '62d34547c4fefa01b46d83b6d72732305c101251b24867f75322269b3c6cc34d'
VIDEO_SHA256 = '943a3b36ee3e3883ff94eada9ad64dcb058626493d6c3d73c0f9f25a9ebc922f'
REARM_ORIGINAL = '    esp_cam_ctlr_dvp_start_trans(ctlr);\n\n    if ((trans.buffer'
SHORT_FRAME_GUARD = '''    const uint32_t bit = 1U << ctlr->ctlr_id;
    const bool raw_frame_complete = dma_recv_size >= ctlr->fb_size_in_bytes &&
        dma_recv_size - ctlr->fb_size_in_bytes <= ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE;
    if (!ctlr->pic_format_jpeg && raw_frame_complete) {
        factory_dvp_trace.valid_mask |= bit;
    }
    if (!ctlr->pic_format_jpeg && !raw_frame_complete &&
        (factory_dvp_trace.valid_mask & bit)) {
        /* An established raw stream has lost its frame boundary. Do not
         * rearm DMA against bouncing VSYNC/PCLK. Keep the buffer owned until the
         * worker performs the normal safe stop/delete and sensor reopen.
         * Initial sensor warmup and variable-length JPEG remain unchanged. */
        factory_dvp_trace.halted_mask |= bit;
        cam_ll_stop(ctlr->hal.hw);
    } else {
        /* The EOF handler already stopped this transaction successfully.
         * Keep its buffer in trans, without stopping the same DMA twice. */
        ctlr->cur_buf = NULL;
        esp_cam_ctlr_dvp_start_trans(ctlr);
    }

    if ((trans.buffer'''
VIDEO_STOP = '''static esp_err_t common_video_stop_impl(struct esp_video *video, bool restart_sensor)
{
    esp_video_device_common_t *common = VIDEO_DEVICE_COMMON(video);
    if (!common->cam_ctrl_handle) { return ESP_OK; }

    /* Drain capture while the sensor still supplies pixel clocks. Gating the
     * sensor first can strand a posted AXI write with an incomplete payload. */
    factory_camera_dvp_stop_stage(1);
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_stop(common->cam_ctrl_handle), TAG, "failed to stop CAM ctlr");
    factory_camera_dvp_stop_stage(2);
    if (common->intf->stop) {
        ESP_RETURN_ON_ERROR(common->intf->stop(common), TAG, "device stop failed");
    }
    esp_err_t sensor_result = ESP_OK;
    if (restart_sensor) {
        assert(common->cam.sensor);
        int flags = 0;
        factory_camera_dvp_stop_stage(3);
        sensor_result = esp_cam_sensor_ioctl(common->cam.sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &flags);
        factory_camera_dvp_stop_stage(4);
    }
    /* A disconnected sensor must not retain an already stopped controller. */
    factory_camera_dvp_stop_stage(5);
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_disable(common->cam_ctrl_handle), TAG, "failed to disable CAM ctlr");
    factory_camera_dvp_stop_stage(6);
    ESP_RETURN_ON_ERROR(esp_cam_ctlr_del(common->cam_ctrl_handle), TAG, "failed to delete CAM ctlr");
    common->cam_ctrl_handle = NULL;
    factory_camera_dvp_stop_stage(7);
    /* The sensor may already be physically absent. DMA/controller teardown
     * is complete, so its SCCB NACK must not retain STREAMON or the lease. */
    if (sensor_result != ESP_OK) {
        ESP_LOGW(TAG, "Sensor disconnected during stop: %s", esp_err_to_name(sensor_result));
    }
    return ESP_OK;
}'''


def patch_video(source):
    if hashlib.sha256(source).hexdigest() != VIDEO_SHA256:
        raise ValueError('Video source changed; review the capture shutdown ordering fix')
    text = source.decode()
    begin = text.index('static esp_err_t common_video_stop_impl(')
    end = text.index('\nstatic esp_err_t common_video_start(', begin)
    return (text[:begin]+VIDEO_STOP+'\n'+text[end:]).replace(
        'static const char *TAG = "video_common";',
        'extern void factory_camera_dvp_stop_stage(unsigned stage);\n\nstatic const char *TAG = "video_common";')
STOP_ORIGINAL = '    return gdma_stop(dma->dma_chan);'
STOP_REPLACEMENT = '''    esp_err_t ret = gdma_stop(dma->dma_chan);
    if (ret != ESP_OK) { return ret; }
#if CONFIG_IDF_TARGET_ESP32S31
    int group, channel;
    ret = gdma_get_group_channel_id(dma->dma_chan, &group, &channel);
    if (ret != ESP_OK) { return ret; }
    if (group != GDMA_LL_AXI_GROUP_START_ID || channel < 0 || channel >= 3) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Descriptor STOP alone does not quiesce the AXI command engine. Follow
     * IDF's AXI shutdown order: inhibit new commands before waiting for reset
     * safety. Keep inhibition and ownership on timeout; rearm only once safe. */
    axi_dma_ll_rx_abort(AXI_DMA_LL_GET_HW(0), channel, true);
    for (unsigned wait = 0; wait < 200U; ++wait) {
        const bool parked = axi_dma_ll_rx_is_desc_fsm_idle(AXI_DMA_LL_GET_HW(0), channel);
        const bool safe = axi_dma_ll_rx_is_reset_avail(AXI_DMA_LL_GET_HW(0), channel);
        factory_camera_dvp_stop_state(parked, safe, 0);
        if (safe) {
            if (!parked) {
                ret = gdma_reset(dma->dma_chan);
                if (ret != ESP_OK) { return ret; }
                factory_camera_dvp_stop_state(parked, safe, 1);
            }
            axi_dma_ll_rx_abort(AXI_DMA_LL_GET_HW(0), channel, false);
            return ESP_OK;
        }
        esp_rom_delay_us(1);
    }
    factory_camera_dvp_stop_registers(channel,
        AXI_DMA_LL_GET_HW(0)->in[channel].conf.in_conf0.val,
        AXI_DMA_LL_GET_HW(0)->in[channel].conf.in_link1.val,
        AXI_DMA_LL_GET_HW(0)->in[channel].conf.in_state.val,
        AXI_DMA_LL_GET_HW(0)->in[channel].conf.infifo_status.val,
        AXI_DMA_LL_GET_HW(0)->infifo_status1_chn[channel].val,
        AXI_DMA_LL_GET_HW(0)->wresp_cnt.val,
        AXI_DMA_LL_GET_HW(0)->rresp_cnt.val);
    return ESP_ERR_TIMEOUT;
#else
    return ESP_OK;
#endif'''


def patch_clock(source):
    if hashlib.sha256(source).hexdigest() != CLOCK_SHA256:
        raise ValueError('Clock hooks changed; review the pinned MSPI transition guard')
    return (source.decode()
            .replace('#if !CONFIG_APP_BUILD_TYPE_PURE_RAM_APP',
                     '/* Rewriting an unchanged MSPI divider can interrupt active DMA. */\n'
                     'static bool s_factory_mspi_low_speed;\n\n#if !CONFIG_APP_BUILD_TYPE_PURE_RAM_APP')
            .replace('if (BELOW_FREQ_THRESHOLD(target_cpu_freq)) {',
                     'if (BELOW_FREQ_THRESHOLD(target_cpu_freq) && !s_factory_mspi_low_speed) {')
            .replace('        mspi_timing_change_speed_mode_cache_safe(true);\n    }\n#else',
                     '        mspi_timing_change_speed_mode_cache_safe(true);\n'
                     '        s_factory_mspi_low_speed = true;\n    }\n#else')
            .replace('if (!BELOW_FREQ_THRESHOLD(target_cpu_freq)) {',
                     'if (!BELOW_FREQ_THRESHOLD(target_cpu_freq) && s_factory_mspi_low_speed) {')
            .replace('        mspi_timing_change_speed_mode_cache_safe(false);\n    }\n#else',
                     '        mspi_timing_change_speed_mode_cache_safe(false);\n'
                     '        s_factory_mspi_low_speed = false;\n    }\n#else'))


def patch_controller(source):
    digest = hashlib.sha256(source).hexdigest()
    experimental = os.environ.get('FACTORY_EXPERIMENTAL_IDF') == '1'
    # 0dbf385b4a1c with the existing frame-tail patch changes only clock
    # acquire/release APIs relative to the pinned controller input.
    if digest != CONTROLLER_SHA256 and not (experimental and digest ==
            '21acc0ba7e7e1a12835a1d78f6c7daaa352c69101b8bdae211149f1e4b77c411'):
        raise ValueError('DVP controller changed; review the pinned frame-boundary fix')
    trace = '''
/* Retain only bounded capture counters if a peripheral interrupt panics. */
static COREDUMP_DRAM_ATTR volatile struct {
    uint32_t starts, frames, stop_timeouts, abnormal_frames, stop_stage, bytes[8];
    uint32_t stop_parked, stop_safe, safe_resets;
    uint32_t stop_regs[8], eof_events, pending_bytes;
    uint32_t valid_mask, halted_mask;
} factory_dvp_trace;
void factory_camera_dvp_stop_stage(unsigned stage) { factory_dvp_trace.stop_stage = stage; }
void IRAM_ATTR factory_camera_dvp_stop_state(unsigned parked, unsigned safe, unsigned reset)
{
    factory_dvp_trace.stop_parked = parked;
    factory_dvp_trace.stop_safe = safe;
    factory_dvp_trace.safe_resets += reset;
}
void IRAM_ATTR factory_camera_dvp_stop_registers(unsigned channel, uint32_t config, uint32_t link,
    uint32_t state, uint32_t fifo, uint32_t fifo1, uint32_t writes, uint32_t reads)
{
    factory_dvp_trace.stop_regs[0] = channel;
    factory_dvp_trace.stop_regs[1] = config;
    factory_dvp_trace.stop_regs[2] = link;
    factory_dvp_trace.stop_regs[3] = state;
    factory_dvp_trace.stop_regs[4] = fifo;
    factory_dvp_trace.stop_regs[5] = fifo1;
    factory_dvp_trace.stop_regs[6] = writes;
    factory_dvp_trace.stop_regs[7] = reads;
}
int factory_camera_dvp_diagnostics(char *out, size_t capacity)
{
    return snprintf(out, capacity,
        "{\\"starts\\":%lu,\\"frames\\":%lu,\\"stop_timeouts\\":%lu,\\"abnormal\\":%lu,\\"stop_stage\\":%lu,"
        "\\"stop_parked\\":%lu,\\"stop_safe\\":%lu,\\"safe_resets\\":%lu,"
        "\\"stop_regs\\":[%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu],\\"eof_events\\":%lu,\\"pending_bytes\\":%lu,"
        "\\"bytes\\":[%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu]}",
        (unsigned long)factory_dvp_trace.starts, (unsigned long)factory_dvp_trace.frames,
        (unsigned long)factory_dvp_trace.stop_timeouts, (unsigned long)factory_dvp_trace.abnormal_frames,
        (unsigned long)factory_dvp_trace.stop_stage,
        (unsigned long)factory_dvp_trace.stop_parked, (unsigned long)factory_dvp_trace.stop_safe,
        (unsigned long)factory_dvp_trace.safe_resets,
        (unsigned long)factory_dvp_trace.stop_regs[0], (unsigned long)factory_dvp_trace.stop_regs[1],
        (unsigned long)factory_dvp_trace.stop_regs[2], (unsigned long)factory_dvp_trace.stop_regs[3],
        (unsigned long)factory_dvp_trace.stop_regs[4], (unsigned long)factory_dvp_trace.stop_regs[5],
        (unsigned long)factory_dvp_trace.stop_regs[6], (unsigned long)factory_dvp_trace.stop_regs[7],
        (unsigned long)factory_dvp_trace.eof_events, (unsigned long)factory_dvp_trace.pending_bytes,
        (unsigned long)factory_dvp_trace.bytes[0], (unsigned long)factory_dvp_trace.bytes[1],
        (unsigned long)factory_dvp_trace.bytes[2], (unsigned long)factory_dvp_trace.bytes[3],
        (unsigned long)factory_dvp_trace.bytes[4], (unsigned long)factory_dvp_trace.bytes[5],
        (unsigned long)factory_dvp_trace.bytes[6], (unsigned long)factory_dvp_trace.bytes[7]);
}
'''
    return (source.decode().replace('    cam_ll_fifo_reset(ctlr->hal.hw);\n', '')
            .replace('    /* Discard any partial sample left at the previous VSYNC boundary. */\n', '')
            .replace('/* A short frame is incomplete; extra bytes are isolated in the DMA tail buffer. */',
                     '/* The separate tail absorbs up to 64 bytes after the complete raw image. */')
            .replace('if (dma_recv_size < ctlr->fb_size_in_bytes) {',
                     'if (dma_recv_size < ctlr->fb_size_in_bytes ||\n'
                     '            dma_recv_size - ctlr->fb_size_in_bytes > ESP_CAM_CTLR_DVP_DMA_FRAME_TAIL_SIZE) {')
            .replace('#include "../../dvp_share_ctrl.h"\n', '#include "../../dvp_share_ctrl.h"\n'+trace)
            .replace('#include <sys/lock.h>', '#include <sys/lock.h>\n#include <stdio.h>')
            .replace('    bool buffer_ready = false;', '    ++factory_dvp_trace.starts;\n    bool buffer_ready = false;')
            .replace('    bool start = false;', '    factory_dvp_trace.stop_stage = 0;\n    bool start = false;')
            .replace('        ctlr->cur_buf = NULL;\n        ctlr->dvp_fsm = ESP_CAM_CTLR_DVP_CAM_FSM_STARTED;',
                     '        factory_dvp_trace.valid_mask &= ~(1U << ctlr->ctlr_id);\n'
                     '        factory_dvp_trace.halted_mask &= ~(1U << ctlr->ctlr_id);\n'
                     '        ctlr->cur_buf = NULL;\n        ctlr->dvp_fsm = ESP_CAM_CTLR_DVP_CAM_FSM_STARTED;')
            .replace('    esp_cam_ctlr_dvp_cam_t *ctlr = (esp_cam_ctlr_dvp_cam_t *)user_data;',
                     '    esp_cam_ctlr_dvp_cam_t *ctlr = (esp_cam_ctlr_dvp_cam_t *)user_data;\n'
                     '    (void)dma_chan;\n'
                     '    if (factory_dvp_trace.halted_mask & (1U << ctlr->ctlr_id)) { return false; }')
            .replace(REARM_ORIGINAL, SHORT_FRAME_GUARD)
            .replace('        ctlr->cur_buf = NULL;\n        ESP_RETURN_ON_ERROR_ISR(esp_cam_ctlr_dvp_dma_stop(&ctlr->dma), TAG, "failed to stop DMA");',
                     '        ESP_RETURN_ON_ERROR_ISR(esp_cam_ctlr_dvp_dma_stop(&ctlr->dma), TAG, "failed to stop DMA");\n        ctlr->cur_buf = NULL;')
            .replace('    size_t dma_recv_size = esp_cam_ctlr_dvp_dma_get_recv_size(&ctlr->dma);',
                     '    ++factory_dvp_trace.eof_events;\n'
                     '    factory_dvp_trace.abnormal_frames += event_data->flags.abnormal_eof;\n'
                     '    if (esp_cam_ctlr_dvp_dma_stop(&ctlr->dma) != ESP_OK) {\n'
                     '        ++factory_dvp_trace.stop_timeouts;\n'
                     '        factory_dvp_trace.pending_bytes = esp_cam_ctlr_dvp_dma_get_recv_size(&ctlr->dma);\n'
                     '        return false;\n    }\n'
                     '    size_t dma_recv_size = esp_cam_ctlr_dvp_dma_get_recv_size(&ctlr->dma);\n'
                     '    factory_dvp_trace.bytes[factory_dvp_trace.frames++ % 8U] = dma_recv_size;')
            .replace('        cam_hal_stop_streaming(&ctlr->hal);\n        esp_cam_ctlr_dvp_dma_stop(&ctlr->dma);\n        ctlr->dvp_fsm = ESP_CAM_CTLR_DVP_CAM_FSM_ENABLED;\n        ret = ESP_OK;',
                     '        ret = esp_cam_ctlr_dvp_dma_stop(&ctlr->dma);\n'
                     '        if (ret == ESP_OK) {\n            cam_hal_stop_streaming(&ctlr->hal);\n'
                     '            ctlr->dvp_fsm = ESP_CAM_CTLR_DVP_CAM_FSM_ENABLED;\n        }'))


def patch(source):
    if hashlib.sha256(source).hexdigest() != PINNED_SHA256:
        raise ValueError('DVP DMA source changed; review the pinned S31 burst alignment patch')
    text = source.decode()
    if any(text.count(anchor) != 1 for anchor in (ORIGINAL, START_ORIGINAL, DESC_ORIGINAL, BURST_ORIGINAL, STOP_ORIGINAL, TAIL_ORIGINAL)):
        raise ValueError('DVP DMA alignment assignment is no longer unique')
    # S31 GDMA enables descriptor bursts on the assumption that descriptors
    # reside in internal SRAM. Keep pixel buffers in PSRAM, descriptors in SRAM.
    return (text.replace(ORIGINAL, REPLACEMENT)
            .replace(START_ORIGINAL, START_REPLACEMENT)
            .replace(DESC_ORIGINAL, DESC_REPLACEMENT)
            .replace(BURST_ORIGINAL, BURST_REPLACEMENT)
            .replace(STOP_ORIGINAL, STOP_REPLACEMENT)
            .replace(TAIL_ORIGINAL, TAIL_REPLACEMENT)
            .replace('#include "esp_macros.h"', '#include "esp_macros.h"\n#include "hal/axi_dma_ll.h"\n#include "hal/gdma_ll.h"\n#include "esp_rom_sys.h"\n'
                     'extern void factory_camera_dvp_stop_state(unsigned parked, unsigned safe, unsigned reset);\n'
                     'extern void factory_camera_dvp_stop_registers(unsigned channel, uint32_t config, uint32_t link,\n'
                     '    uint32_t state, uint32_t fifo, uint32_t fifo1, uint32_t writes, uint32_t reads);'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--controller', action='store_true')
    parser.add_argument('--clock', action='store_true')
    parser.add_argument('--video', action='store_true')
    args = parser.parse_args()
    try:
        fn = patch_video if args.video else patch_clock if args.clock else patch_controller if args.controller else patch
        result = fn(args.source.read_bytes())
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)


if __name__ == '__main__':
    main()
