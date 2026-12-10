#!/usr/bin/env python3
"""Generate checked private DWC2 headers with the validated S31 IRQ default."""
from pathlib import Path
import hashlib
import importlib.util
import sys

COMMON_SHA = '1bbfe05848a9de8275fc8650176c847a89f5b5d550556f7f47085e1ce31af637'
PORT_SHA = '5465d886b354ef9a419931905cc2081bb0c9ef52ced7e4e7434fa420f8d72eec'


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise RuntimeError('pinned IRQ anchor changed: ' + before[:70])
    return text.replace(before, after, 1)


def patch_port(data):
    if hashlib.sha256(data).hexdigest() != PORT_SHA:
        raise RuntimeError('unreviewed DWC2 ESP32 platform SHA')
    text = data.decode()
    text = replace_once(text, '#include "esp_intr_alloc.h"', '''#include "esp_intr_alloc.h"
#include "esp_cpu.h"
#include "esp_log.h"

#ifndef PORT_DWC2_IRQ_LEVEL3
#define PORT_DWC2_IRQ_LEVEL3 1
#endif
#if PORT_DWC2_IRQ_LEVEL3 != 0 && PORT_DWC2_IRQ_LEVEL3 != 1
#error PORT_DWC2_IRQ_LEVEL3 must be 0 or 1
#endif''')
    text = replace_once(text, 'static intr_handle_t usb_ih[TU_ARRAY_SIZE(_dwc2_controller)];',
                        '''static intr_handle_t usb_ih[TU_ARRAY_SIZE(_dwc2_controller)];
#if TU_CHECK_MCU(OPT_MCU_ESP32S31)
static bool port_irq_reported[TU_ARRAY_SIZE(_dwc2_controller)];
#endif''')
    text = replace_once(text, '''TU_ATTR_ALWAYS_INLINE static inline void dwc2_int_set(uint8_t rhport, tusb_role_t role, bool enabled) {
  if (enabled)''', '''TU_ATTR_ALWAYS_INLINE static inline void dwc2_int_set(uint8_t rhport, tusb_role_t role, bool enabled) {
#if TU_CHECK_MCU(OPT_MCU_ESP32S31)
  if (role == TUSB_ROLE_DEVICE) {
    // Allocation/free are task APIs. The project initializes on its pinned
    // USB task; do not allocate, free or print if miscalled from an ISR.
    if (xPortInIsrContext()) {
      return;
    }
    if (rhport >= TU_ARRAY_SIZE(usb_ih)) {
      return;
    }
    if (enabled) {
      if (usb_ih[rhport] != NULL) {
        return; // Repeated enable must not allocate another handle.
      }
      const int flags = PORT_DWC2_IRQ_LEVEL3 ? ESP_INTR_FLAG_LEVEL3 : ESP_INTR_FLAG_LOWMED;
      intr_handle_t allocated = NULL;
      const esp_err_t err = esp_intr_alloc(_dwc2_controller[rhport].irqnum, flags,
          dwc2_int_handler_wrap, (void*)(uintptr_t)tu_u16(role, rhport), &allocated);
      if (err != ESP_OK || allocated == NULL) {
        ESP_LOGE("usbx_irq", "DWC2 interrupt allocation failed: %d", (int)err);
        return;
      }
      usb_ih[rhport] = allocated;
      // Allocation is performed by PORT's pinned USB task. Read the CPU-local
      // priority only on the owning CPU; never log from an interrupt handler.
      if (!port_irq_reported[rhport] && !xPortInIsrContext()) {
        const int cpu = esp_intr_get_cpu(allocated);
        const int intno = esp_intr_get_intno(allocated);
        int priority = -1;
        if (cpu == esp_cpu_get_core_id() && intno >= 0 && intno < SOC_CPU_INTR_NUM) {
          priority = esp_cpu_intr_get_priority(intno);
        }
        ESP_LOGI("usbx_irq", "DWC2 IRQ allocated: source=%u cpu=%d intno=%d priority=%d flags=0x%x",
            (unsigned)_dwc2_controller[rhport].irqnum, cpu, intno, priority, (unsigned)flags);
        port_irq_reported[rhport] = true;
      }
    } else if (usb_ih[rhport] != NULL) {
      const esp_err_t err = esp_intr_free(usb_ih[rhport]);
      if (err == ESP_OK) {
        usb_ih[rhport] = NULL;
      } else {
        ESP_LOGE("usbx_irq", "DWC2 interrupt release failed: %d", (int)err);
      }
    }
    return;
  }
#endif
  if (enabled)''')
    return text


def generate(dcd, common, port):
    if hashlib.sha256(common).hexdigest() != COMMON_SHA:
        raise RuntimeError('unreviewed DWC2 common header SHA')
    spec = importlib.util.spec_from_file_location('port_iso_patch', Path(__file__).with_name('patch_dwc2_iso.py'))
    iso = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(iso)
    source = replace_once(iso.patch(dcd), '#include "dwc2_common.h"', '#include "port_dwc2_common.h"')
    private_common = replace_once(common.decode(), '#include "dwc2_esp32.h"', '#include "port_dwc2_esp32.h"')
    return {'dcd_dwc2.c': source, 'port_dwc2_common.h': private_common, 'port_dwc2_esp32.h': patch_port(port)}


if __name__ == '__main__':
    try:
        dcd, common, port, output = map(Path, sys.argv[1:])
        output.mkdir(parents=True, exist_ok=True)
        for name, text in generate(dcd.read_bytes(), common.read_bytes(), port.read_bytes()).items():
            path = output / name
            if not path.exists() or path.read_text() != text:
                path.write_text(text)
    except Exception as exc:
        sys.exit(f'PORT DWC2 IRQ generation failed: {exc}')
