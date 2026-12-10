#!/usr/bin/env python3
"""Use two raw MMAPs and a bounded discard sink in PORT-private SDK copies."""
import argparse,hashlib
from pathlib import Path
PINS={
 'dma':'5eb7aa7e0df1e0f5a6575ee664fd79856ef603b8b99eacfaf60fffa050207a4e',
 'controller':'08471797aa7dfd27cc8d9823bcc6ca7341637a75dbc171a2a8687f50ff1f31cb',
 'buffer':'868730ca7a0893f03940282037ca882acbc4b3945242f9c43ca0285004895c88',
}
def once(text,before,after):
 if text.count(before)!=1:raise ValueError('Stream-buffer anchor changed: '+before[:75])
 return text.replace(before,after)
def patch(source,kind):
 if hashlib.sha256(source).hexdigest()!=PINS[kind]:raise ValueError('Stream-buffer prerequisite changed: '+kind)
 text=source.decode()
 if kind=='dma':
  text=once(text,'static size_t IRAM_ATTR esp_cam_ctlr_dvp_config_dma_desc(',
   'extern bool IRAM_ATTR usbd_camera_discard_is_buffer(const void *buffer);\n_Static_assert(ESP_CAM_CTLR_DVP_DMA_DESC_BUFFER_MAX_SIZE <= 4096U, "Discard sink must hold a complete DMA node");\n\nstatic size_t IRAM_ATTR esp_cam_ctlr_dvp_config_dma_desc(')
  text=once(text,'    size_t n = 0;\n\n    while (size)',
   '    size_t n = 0;\n    const bool discard = usbd_camera_discard_is_buffer(buffer);\n\n    while (size)')
  text=once(text,'        buffer += node_size;',
   '''        /* A dropped frame writes each bounded DMA chunk into the same
         * private sink. No application-owned frame is overwritten. */
        if (!discard) { buffer += node_size; }''')
 elif kind=='controller':
  text=once(text,'extern void *usbd_camera_backup_alloc(size_t alignment, size_t size, uint32_t caps);',
   '''extern void *usbd_camera_backup_alloc(size_t alignment, size_t size, uint32_t caps);
extern void *usbd_camera_discard_alloc(size_t alignment, size_t size, uint32_t caps);
extern void usbd_camera_discard_free(void *buffer);
extern unsigned usbd_camera_capture_clock_divider(void);
extern bool IRAM_ATTR usbd_camera_capture_recover_short(unsigned controller, bool jpeg, bool established,
    bool complete, bool abnormal_eof, size_t received, size_t expected);
extern void usbd_camera_capture_recovery_reset(unsigned controller);
extern unsigned IRAM_ATTR usbd_camera_capture_recovery_generation(unsigned controller);
extern bool IRAM_ATTR usbd_camera_capture_recovery_halt(unsigned controller, unsigned generation);
extern bool IRAM_ATTR usbd_camera_discard_is_buffer(const void *buffer);
extern size_t IRAM_ATTR usbd_camera_discard_sync_bytes(const void *buffer, size_t size);''')
  text=once(text,'    ++factory_dvp_trace.eof_events;',
   '''    const unsigned capture_generation = usbd_camera_capture_recovery_generation(ctlr->ctlr_id);
    ++factory_dvp_trace.eof_events;''')
  text=once(text,'        factory_dvp_trace.halted_mask |= bit;\n        cam_ll_stop(ctlr->hal.hw);',
   '''        factory_dvp_trace.halted_mask |= bit;
        cam_ll_stop(ctlr->hal.hw);
        /* Publish only this ISR's run, after checked DMA stop and CAM stop.
         * A concurrent controller restart invalidates the entry token. */
        (void)usbd_camera_capture_recovery_halt(ctlr->ctlr_id, capture_generation);''')
  text=once(text,'            cam_ll_set_core_clock_divider(ctlr_id, 2, 0, 0);',
   '''            /* PLL120M / 1 keeps the DVP sampling domain above the fast
             * sensor PCLK. /2 remains a volatile same-boot comparison. */
            cam_ll_set_core_clock_divider(ctlr_id, usbd_camera_capture_clock_divider(), 0, 0);''')
  text=once(text,'    if (!ctlr->pic_format_jpeg && !raw_frame_complete &&\n        (factory_dvp_trace.valid_mask & bit)) {',
   '''    /* A successfully stopped DMA is reset-safe. Discard a bounded,
     * isolated raw short frame and arm the next transaction; persistent,
     * abnormal or large faults retain the original checked reopen path. */
    const bool rearm_short = usbd_camera_capture_recover_short(ctlr->ctlr_id, ctlr->pic_format_jpeg,
        (factory_dvp_trace.valid_mask & bit) != 0, raw_frame_complete, event_data->flags.abnormal_eof,
        dma_recv_size, ctlr->fb_size_in_bytes);
    if (!ctlr->pic_format_jpeg && !raw_frame_complete &&
        (factory_dvp_trace.valid_mask & bit) && !rearm_short) {''')
  text=once(text,'        factory_dvp_trace.valid_mask &= ~(1U << ctlr->ctlr_id);',
   '''        usbd_camera_capture_recovery_reset(ctlr->ctlr_id);
        factory_dvp_trace.valid_mask &= ~(1U << ctlr->ctlr_id);''')
  text=once(text,'usbd_camera_backup_alloc(alignment_size, fb_size_in_bytes, DVP_CAM_BK_BUFFER_ALLOC_CAPS)',
   'usbd_camera_discard_alloc(alignment_size, fb_size_in_bytes, DVP_CAM_BK_BUFFER_ALLOC_CAPS)')
  assert text.count('usbd_camera_backup_free(ctlr->backup_buffer);')==2
  text=text.replace('usbd_camera_backup_free(ctlr->backup_buffer);','usbd_camera_discard_free(ctlr->backup_buffer);')
  text=once(text,'esp_cache_msync((void *)(trans.buffer), ctlr->fb_size_in_bytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C)',
   'esp_cache_msync((void *)(trans.buffer), usbd_camera_discard_sync_bytes(trans.buffer, ctlr->fb_size_in_bytes), ESP_CACHE_MSYNC_FLAG_DIR_M2C)')
  text=once(text,'    ESP_RETURN_ON_FALSE(ctlr->backup_buffer, ESP_ERR_INVALID_STATE, TAG, "back_buffer is not available");',
   '''    ESP_RETURN_ON_FALSE(ctlr->backup_buffer, ESP_ERR_INVALID_STATE, TAG, "back_buffer is not available");
    ESP_RETURN_ON_FALSE(!usbd_camera_discard_is_buffer(ctlr->backup_buffer), ESP_ERR_NOT_SUPPORTED,
                        TAG, "discard sink cannot be exposed as an image");''')
  text=once(text,
   '''    PERIPH_RCC_ACQUIRE_ATOMIC(cam_periph_signals.buses[ctlr_id].module, ref_count) {
        if (ref_count == 0) {
            cam_ll_reset_register(ctlr_id);
            cam_ll_enable_bus_clock(ctlr_id, false);
        }
    }''',
   '''    /* Drop this camera's shared LCDCAM reference. Only the last owner
     * may reset the peripheral and disable its bus clocks. */
    PERIPH_RCC_RELEASE_ATOMIC(cam_periph_signals.buses[ctlr_id].module, ref_count) {
        if (ref_count == 0) {
            cam_ll_reset_register(ctlr_id);
            cam_ll_enable_bus_clock(ctlr_id, false);
        }
    }''')
 else:
  text=once(text,'static const char *TAG = "esp_video_buffer";',
   '''static const char *TAG = "esp_video_buffer";
extern void *usbd_camera_stream_alloc(size_t alignment, size_t size, uint32_t caps);
extern void usbd_camera_backup_free(void *buffer);''')
  text=once(text,'heap_caps_aligned_alloc(info->align_size, align_size, info->caps)',
   'usbd_camera_stream_alloc(info->align_size, align_size, info->caps)')
  assert text.count('heap_caps_free(buffer->element[i].buffer);')==1
  text=text.replace('heap_caps_free(buffer->element[i].buffer);','usbd_camera_backup_free(buffer->element[i].buffer);')
  text=once(text,'heap_caps_free(element->buffer);','usbd_camera_backup_free(element->buffer);')
 return text
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('--kind',choices=PINS,required=True);p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
 try:result=patch(a.source.read_bytes(),a.kind)
 except ValueError as e:p.error(str(e))
 a.output.parent.mkdir(parents=True,exist_ok=True)
 if not a.output.exists() or a.output.read_text()!=result:a.output.write_text(result)
