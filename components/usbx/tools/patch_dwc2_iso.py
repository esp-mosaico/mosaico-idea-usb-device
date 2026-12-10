#!/usr/bin/env python3
"""Generate PORT's pinned Slave-mode long ISO service scheduler privately."""
from pathlib import Path
import hashlib
import sys

PINNED_SHA256 = '27678dabda2c227c1d472d6cd6b77770287c399cf4944f061e594561ef9be4b3'


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise RuntimeError(f'pinned DWC2 anchor changed: {before[:80]!r}')
    return text.replace(before, after, 1)


def patch(source):
    if hashlib.sha256(source).hexdigest() != PINNED_SHA256:
        raise RuntimeError('unreviewed TinyUSB DWC2 source SHA; refusing patch')
    text = source.decode()
    text = replace_once(text, '#include "dwc2_common.h"',
                        '#include "dwc2_common.h"\n#include "usbx_dwc2_iso.h"')
    text = replace_once(text, '  uint8_t iso_retry; // ISO retry counter',
                        '  uint8_t iso_retry; // ISO retry counter\n  port_iso_xfer_t port_iso;')
    text = replace_once(text, '  bool sof_en;\n} dcd_data_t;',
                        '  bool sof_en;\n  uint32_t port_iso_work;\n  uint32_t port_iso_nak;\n  bool port_iso_nak_requested;\n  bool port_iso_sof_owned;\n} dcd_data_t;')
    text = replace_once(text, 'static tud_configure_dwc2_t _tud_cfg = CFG_TUD_CONFIGURE_DWC2_DEFAULT;',
                        '''static tud_configure_dwc2_t _tud_cfg = CFG_TUD_CONFIGURE_DWC2_DEFAULT;

static void port_iso_cancel(uint8_t rhport, uint8_t epnum, uint8_t dir);
static void port_iso_activate(uint8_t rhport, const tusb_desc_endpoint_t* desc);
static void port_iso_queue(uint8_t rhport, uint8_t epnum, uint8_t dir);
static void port_iso_rx_phase(uint8_t rhport, uint8_t epnum, uint8_t frame);
static bool port_iso_complete(uint8_t rhport, uint8_t epnum, uint8_t dir, uint16_t bytes);
static void port_iso_poll(uint8_t rhport);''')
    text = replace_once(text, '''  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
  xfer->max_size = tu_edpt_packet_size(p_endpoint_desc);''',
                        '''  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
  usbd_spin_lock(true); // ESP portMUX is safe in task and ISR context.
  port_iso_cancel(rhport, epnum, dir);
  usbd_spin_unlock(true);
  xfer->max_size = tu_edpt_packet_size(p_endpoint_desc);''')
    text = replace_once(text, '  dwc2->daintmsk |= TU_BIT(epnum + DAINT_SHIFT(dir));\n}',
                        '  dwc2->daintmsk |= TU_BIT(epnum + DAINT_SHIFT(dir));\n  usbd_spin_lock(true);\n  port_iso_activate(rhport, p_endpoint_desc);\n  usbd_spin_unlock(true);\n}')
    text = replace_once(text, '''  if (dsts.enum_speed == DCFG_SPEED_HIGH) {
    xfer->interval = 1 << (p_endpoint_desc->bInterval - 1);''',
                        '''  if (p_endpoint_desc->bInterval == 0) {
    xfer->interval = 0; // Non-periodic endpoints have no service interval.
  } else if (dsts.enum_speed == DCFG_SPEED_HIGH) {
    xfer->interval = 1 << (p_endpoint_desc->bInterval - 1);''')
    text = replace_once(text, '  const uint32_t stall_mask = (stall ? EPCTL_STALL : 0);',
                        '  usbd_spin_lock(true); // Metadata only; never lock across the pinned hardware waits.\n  port_iso_cancel(rhport, epnum, dir);\n  usbd_spin_unlock(true);\n  const uint32_t stall_mask = (stall ? EPCTL_STALL : 0);')
    text = replace_once(text, '  dwc2->dctl |= DCTL_SDIS;\n}',
                        '''  dwc2->dctl |= DCTL_SDIS;
  usbd_spin_lock(true);
  for (uint8_t epnum = 1; epnum < dwc2_ep_count(dwc2); ++epnum) {
    port_iso_cancel(rhport, epnum, TUSB_DIR_OUT);
    port_iso_cancel(rhport, epnum, TUSB_DIR_IN);
  }
  usbd_spin_unlock(true);
}''')
    before = '''    const uint32_t odd_now = dsts.frame_number & 1u;
    if (odd_now != 0) {
      depctl.set_data0_iso_even = 1;
    } else {
      depctl.set_data1_iso_odd = 1;
    }'''
    after = '''    if (xfer->port_iso.eligible) {
      // The endpoint is disabled until the preparation microframe. Program
      // the scheduled service parity, never the late interrupt's parity.
      depctl.set_data0_iso_even = 0;
      depctl.set_data1_iso_odd = 0;
      if ((xfer->port_iso.target & 1u) != 0) {
        depctl.set_data1_iso_odd = 1;
      } else {
        depctl.set_data0_iso_even = 1;
      }
    } else {
      const uint32_t odd_now = dsts.frame_number & 1u;
      if (odd_now != 0) {
        depctl.set_data0_iso_even = 1;
      } else {
        depctl.set_data1_iso_odd = 1;
      }
    }'''
    text = replace_once(text, before, after)
    before = '  if (xfer->max_size == 0) {'
    if text.count(before) != 2:
        raise RuntimeError('pinned DWC2 transfer admission anchors changed')
    text = text.replace(before, '''  if (xfer->max_size == 0 ||
      (xfer->port_iso.eligible && (xfer->port_iso.state != PORT_ISO_IDLE || total_bytes > xfer->max_size))) {''')
    text = replace_once(text, '// optional dcd configuration, called by tud_configure()',
                        '#include "usbx_dwc2_iso.inc"\n\n// optional dcd configuration, called by tud_configure()')
    text = replace_once(text, '    dwc2->gintmsk &= ~GINTMSK_SOFM;\n  }\n}\n\n/*------------------------------------------------------------------*/',
                        '    if (_dcd_data.port_iso_work == 0) {\n      dwc2->gintmsk &= ~GINTMSK_SOFM;\n    }\n  }\n}\n\n/*------------------------------------------------------------------*/')
    text = replace_once(text, '      xfer_status[n][1-d].max_size = 0;',
                        '      port_iso_cancel(rhport, n, 1-d);\n      xfer_status[n][1-d].max_size = 0;')
    before = '''    // Schedule packets to be sent within interrupt
    edpt_schedule_packets(rhport, epnum, dir);'''
    after = '''    // Long ISO data is staged until its service preparation microframe.
    if (xfer->port_iso.eligible) {
      port_iso_queue(rhport, epnum, dir);
    } else {
      edpt_schedule_packets(rhport, epnum, dir);
    }'''
    text = replace_once(text, before, after)
    before = '''    // Schedule packets to be sent within interrupt
    // TODO xfer fifo may only available for slave mode
    edpt_schedule_packets(rhport, epnum, dir);'''
    text = replace_once(text, before, after)
    text = replace_once(text, '  tu_memclr(xfer_status, sizeof(xfer_status));',
                        '''  if (_dcd_data.port_iso_nak != 0) {
    dwc2->dctl |= DCTL_CGONAK;
  }
  _dcd_data.port_iso_work = 0;
  _dcd_data.port_iso_nak = 0;
  _dcd_data.port_iso_nak_requested = false;
  _dcd_data.port_iso_sof_owned = false;
  tu_memclr(xfer_status, sizeof(xfer_status));''')
    text = replace_once(text, '''      xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, TUSB_DIR_OUT);

      if (byte_count != 0)''',
                        '''      xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, TUSB_DIR_OUT);
      usbd_spin_lock(true);
      port_iso_rx_phase(rhport, epnum, (uint8_t)grxstsp.frame_number);
      usbd_spin_unlock(true);

      if (byte_count != 0)''')
    text = replace_once(text, '''        dcd_event_xfer_complete(rhport, epnum, xfer->total_len, XFER_RESULT_SUCCESS, true);
      }
      break;''',
                        '''        usbd_spin_lock(true);
        const bool report = port_iso_complete(rhport, epnum, TUSB_DIR_OUT, xfer->total_len);
        usbd_spin_unlock(true);
        if (report) {
          dcd_event_xfer_complete(rhport, epnum, xfer->total_len, XFER_RESULT_SUCCESS, true);
        }
      }
      break;''')
    text = replace_once(text, '''      dcd_event_xfer_complete(rhport, epnum | TUSB_DIR_IN_MASK, xfer->total_len, XFER_RESULT_SUCCESS, true);
    }
  }

  // TX FIFO''',
                        '''      usbd_spin_lock(true);
      const bool report = port_iso_complete(rhport, epnum, TUSB_DIR_IN, xfer->total_len);
      usbd_spin_unlock(true);
      if (report) {
        dcd_event_xfer_complete(rhport, epnum | TUSB_DIR_IN_MASK, xfer->total_len, XFER_RESULT_SUCCESS, true);
      }
    }
  }

  // TX FIFO''')
    text = replace_once(text, '  if (diepint_bm.txfifo_empty && tu_bit_test(dwc2->diepempmsk, epnum)) {',
                        '''  if (diepint_bm.txfifo_empty && tu_bit_test(dwc2->diepempmsk, epnum) &&
      (!xfer->port_iso.eligible || xfer->port_iso.state == PORT_ISO_ARMED)) {''')
    text = replace_once(text, '      const uint16_t xferred_bytes = epin_write_tx_fifo(dwc2, epnum);',
                        '''      const uint16_t xferred_bytes = epin_write_tx_fifo(dwc2, epnum);
      if (xfer->port_iso.eligible && xfer->ff != NULL) {
        xfer->port_iso.fifo_consumed += tu_min16(xferred_bytes,
            xfer->port_iso.fifo_reserved - xfer->port_iso.fifo_consumed);
      }''')
    text = replace_once(text, '    epin_write_tx_fifo(dwc2, epnum);\n\n    // Turn off TXFE',
                        '''    const uint16_t written = epin_write_tx_fifo(dwc2, epnum);
    if (xfer->port_iso.eligible && xfer->ff != NULL) {
      xfer->port_iso.fifo_consumed += tu_min16(written,
          xfer->port_iso.fifo_reserved - xfer->port_iso.fifo_consumed);
    }

    // Turn off TXFE''')
    text = replace_once(text, '''      xfer_ctl_t *xfer = XFER_CTL_BASE(epnum, TUSB_DIR_IN);
      if (xfer->iso_retry > 0)''',
                        '''      xfer_ctl_t *xfer = XFER_CTL_BASE(epnum, TUSB_DIR_IN);
      if (xfer->port_iso.eligible) {
        continue; // Service deadline/async abort is handled after completions.
      }
      if (xfer->iso_retry > 0)''')
    text = replace_once(text, '      epout->intr = intr.value; // Clear interrupt //-V::2584::{otg_int}',
                        '''      if ((intr.value & (DIEPINT_EPDISD | DIEPINT_INEPNE)) != 0) {
        usbd_spin_lock(true);
        if (XFER_CTL_BASE(epnum, dir)->port_iso.eligible) {
          if ((intr.value & DIEPINT_EPDISD) != 0) {
            XFER_CTL_BASE(epnum, dir)->port_iso.disabled_seen = true;
          }
          if (dir == TUSB_DIR_IN && (intr.value & DIEPINT_INEPNE) != 0) {
            XFER_CTL_BASE(epnum, dir)->port_iso.nak_seen = true;
          }
        }
        usbd_spin_unlock(true);
      }
      epout->intr = intr.value; // Clear interrupt //-V::2584::{otg_int}''')
    text = replace_once(text, '''    if (!_dcd_data.sof_en) {
      dwc2->gintmsk &= ~GINTMSK_SOFM;
    }

    dcd_event_sof(rhport, frame, true);''',
                        '''    if (!_dcd_data.sof_en && _dcd_data.port_iso_work == 0) {
      dwc2->gintmsk &= ~GINTMSK_SOFM;
    }

    if (_dcd_data.sof_en || _dcd_data.port_iso_work == 0) {
      dcd_event_sof(rhport, frame, true);
    }''')
    text = replace_once(text, '''      handle_incomplete_iso_in(rhport);
    }
  }
}''',
                        '''      handle_incomplete_iso_in(rhport);
    }
  }
  // RX_COMPLETE / IN XFRC wins over a simultaneous SOF deadline. Audio ISR
  // callbacks may already have queued the next request; inspect fresh state.
  if (_dcd_data.port_iso_work != 0) {
    port_iso_poll(rhport);
  }
}''')
    return text


if __name__ == '__main__':
    try:
        source, output = map(Path, sys.argv[1:])
        result = patch(source.read_bytes())
        output.parent.mkdir(parents=True, exist_ok=True)
        if not output.exists() or output.read_text() != result:
            output.write_text(result)
    except Exception as exc:
        sys.exit(f'PORT DWC2 ISO patch failed: {exc}')
