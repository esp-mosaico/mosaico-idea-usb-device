// SPDX-License-Identifier: MIT
// Included only by the SHA-checked, privately generated DWC2 source.
// HS data intervals 2..8 microframes are supported in Slave mode. Feedback,
// B1, Full Speed, DMA and non-ISO transfers retain the pinned driver's path.

static uint32_t port_iso_bit(uint8_t epnum, uint8_t dir) {
  return 1u << (epnum + 16u * dir);
}

static uint16_t port_iso_now(const dwc2_regs_t* dwc2) {
  const dwc2_dsts_t dsts = {.value = dwc2->dsts};
  return (uint16_t)dsts.frame_number;
}

static void port_iso_sof_update(dwc2_regs_t* dwc2) {
  if (_dcd_data.port_iso_work != 0) {
    if ((dwc2->gintmsk & GINTMSK_SOFM) == 0) {
      _dcd_data.port_iso_sof_owned = true;
      dwc2->gintsts = GINTSTS_SOF;
      dwc2->gintmsk |= GINTMSK_SOFM;
    }
  } else if (_dcd_data.port_iso_sof_owned) {
    _dcd_data.port_iso_sof_owned = false;
    if (!_dcd_data.sof_en) {
      dwc2->gintmsk &= ~GINTMSK_SOFM;
    }
  }
}

static void port_iso_release_nak(dwc2_regs_t* dwc2, uint32_t bit) {
  const uint32_t previous = _dcd_data.port_iso_nak;
  _dcd_data.port_iso_nak &= ~bit;
  if (previous != 0 && _dcd_data.port_iso_nak == 0) {
    dwc2->dctl |= DCTL_CGONAK;
    _dcd_data.port_iso_nak_requested = false;
  }
}

static void port_iso_request_nak(dwc2_regs_t* dwc2) {
  if (!_dcd_data.port_iso_nak_requested &&
      (dwc2->gintsts & GINTSTS_BOUTNAKEFF) == 0 &&
      (dwc2->dctl & DCTL_CGONAK) == 0) {
    dwc2->dctl |= DCTL_SGONAK;
    _dcd_data.port_iso_nak_requested = true;
  }
}

// Called while the existing DCD critical section owns endpoint state.
static void port_iso_cancel(uint8_t rhport, uint8_t epnum, uint8_t dir) {
  dwc2_regs_t* dwc2 = DWC2_REG(rhport);
  port_iso_xfer_t* p = &XFER_CTL_BASE(epnum, dir)->port_iso;
  const uint32_t next_epoch = p->epoch + 1u;
  const bool was_long_iso = p->eligible;
  const uint32_t bit = port_iso_bit(epnum, dir);
  _dcd_data.port_iso_work &= ~bit;
  port_iso_release_nak(dwc2, bit);
  tu_memclr(p, sizeof(*p));
  p->epoch = next_epoch;
  // Quarantine late completion/incomplete flags until the next activation.
  // No request/phase survives close, but it must not enter the legacy retry.
  p->eligible = was_long_iso;
  port_iso_sof_update(dwc2);
}

static void port_iso_activate(uint8_t rhport, const tusb_desc_endpoint_t* desc) {
  dwc2_regs_t* dwc2 = DWC2_REG(rhport);
  const uint8_t epnum = tu_edpt_number(desc->bEndpointAddress);
  const uint8_t dir = tu_edpt_dir(desc->bEndpointAddress);
  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
  port_iso_xfer_t* p = &xfer->port_iso;
  const bool was_long_iso = p->eligible;
  const dwc2_dsts_t dsts = {.value = dwc2->dsts};
  p->eligible = !dma_device_enabled(dwc2) && dsts.enum_speed == DCFG_SPEED_HIGH &&
                epnum != 0 && desc->bmAttributes.xfer == TUSB_XFER_ISOCHRONOUS &&
                desc->bmAttributes.usage == 0 && desc->bmAttributes.sync != TUSB_ISO_EP_ATT_NO_SYNC &&
                desc->bInterval >= 2 && desc->bInterval <= 4;
  if (p->eligible) {
    // Probe every residue in turn; a delayed/missed attempt must not keep
    // selecting the same wrong host phase forever.
    p->probe_phase = (uint8_t)((dsts.frame_number + 1u) & (xfer->interval - 1u));
  }
  if (p->eligible || was_long_iso) {
    dwc2_dep_t* dep = &dwc2->ep[dir == TUSB_DIR_IN ? 0 : 1][epnum];
    dep->intr = DIEPINT_XFRC | DIEPINT_EPDISD;
  }
}

static void port_iso_choose_target(xfer_ctl_t* xfer, uint16_t now) {
  port_iso_xfer_t* p = &xfer->port_iso;
  const uint8_t phase = p->phase_known ? p->phase : p->probe_phase;
  uint16_t distance = (uint16_t)((phase - now) & (xfer->interval - 1u));
  if (distance == 0) {
    distance = xfer->interval;
  }
  p->target = (uint16_t)((now + distance) & PORT_ISO_FRAME_MASK);
}

static void port_iso_queue(uint8_t rhport, uint8_t epnum, uint8_t dir) {
  dwc2_regs_t* dwc2 = DWC2_REG(rhport);
  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
  port_iso_xfer_t* p = &xfer->port_iso;
  ++p->epoch;
  p->state = PORT_ISO_WAIT;
  p->rx_phase_valid = false;
  p->completed = false;
  p->disabled_seen = false;
  p->nak_seen = false;
  p->fifo_reserved = dir == TUSB_DIR_IN && xfer->ff != NULL ?
                       tu_min16(xfer->total_len, tu_fifo_count(xfer->ff)) : 0;
  p->fifo_consumed = 0;
  _dcd_data.port_iso_work |= port_iso_bit(epnum, dir);
  const uint16_t now = port_iso_now(dwc2);
  port_iso_choose_target(xfer, now);
  if (((p->target - now) & PORT_ISO_FRAME_MASK) == 1u) {
    p->state = PORT_ISO_ARMED;
    edpt_schedule_packets(rhport, epnum, dir);
  }
  port_iso_sof_update(dwc2);
}

static void port_iso_rx_phase(uint8_t rhport, uint8_t epnum, uint8_t frame) {
  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, TUSB_DIR_OUT);
  port_iso_xfer_t* p = &xfer->port_iso;
  (void)rhport;
  if (p->eligible && p->state != PORT_ISO_IDLE && p->state != PORT_ISO_WAIT) {
    p->rx_phase = (uint8_t)(frame & (xfer->interval - 1u));
    // FN is documented as the packet's microframe, not a late IRQ timestamp.
    // Do not lock a phase inconsistent with this one-packet service target.
    p->rx_phase_valid = p->rx_phase == (p->target & (xfer->interval - 1u));
  }
}

// Commit phase and release old request state BEFORE the synchronous audio ISR
// callback, which may immediately queue a new request on this same endpoint.
// An abort already in flight must finish disabling/flush before releasing it.
static bool port_iso_complete(uint8_t rhport, uint8_t epnum, uint8_t dir, uint16_t bytes) {
  dwc2_regs_t* dwc2 = DWC2_REG(rhport);
  xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
  port_iso_xfer_t* p = &xfer->port_iso;
  if (!p->eligible) {
    return true;
  }
  if (p->state == PORT_ISO_IDLE || p->state == PORT_ISO_WAIT) {
    return false;
  }
  if (dir == TUSB_DIR_IN || p->rx_phase_valid) {
    p->phase = dir == TUSB_DIR_IN ? (uint8_t)(p->target & (xfer->interval - 1u)) : p->rx_phase;
    p->phase_known = true;
    p->misses = 0;
  } else if (!p->phase_known) {
    p->probe_phase = (uint8_t)((p->probe_phase + 1u) & (xfer->interval - 1u));
  }
  if (p->state != PORT_ISO_ARMED) {
    p->completed = true;
    p->completed_bytes = bytes;
    return false;
  }
  p->state = PORT_ISO_IDLE;
  _dcd_data.port_iso_work &= ~port_iso_bit(epnum, dir);
  port_iso_sof_update(dwc2);
  return true;
}

// No spinning on USB hardware from SOF/incomplete IRQ. Abort completion is
// observed on subsequent SOFs. Until EPDISD (and IN FIFO flush) the buffer is
// retained. Only the failed service is returned; its advanced FIFO/buffer
// pointer is never reused to replay stale samples.
static void port_iso_poll(uint8_t rhport) {
  dwc2_regs_t* dwc2 = DWC2_REG(rhport);
  const uint8_t count = dwc2_ep_count(dwc2);
  for (uint8_t epnum = 1; epnum < count; ++epnum) {
    for (uint8_t dir = 0; dir < 2; ++dir) {
      bool report = false;
      uint16_t bytes = 0;
      uint8_t result = XFER_RESULT_FAILED;
      const uint32_t bit = port_iso_bit(epnum, dir);
      if ((_dcd_data.port_iso_work & bit) == 0) {
        continue;
      }
      usbd_spin_lock(true);
      xfer_ctl_t* xfer = XFER_CTL_BASE(epnum, dir);
      port_iso_xfer_t* p = &xfer->port_iso;
      dwc2_dep_t* dep = &dwc2->ep[dir == TUSB_DIR_IN ? 0 : 1][epnum];
      if ((_dcd_data.port_iso_work & bit) == 0) {
        usbd_spin_unlock(true);
        continue;
      }
      const uint16_t now = port_iso_now(dwc2);
      if (p->state == PORT_ISO_WAIT) {
        const uint16_t distance = (uint16_t)((p->target - now) & PORT_ISO_FRAME_MASK);
        if (distance == 1u && !edpt_is_enabled(dep)) {
          p->state = PORT_ISO_ARMED;
          edpt_schedule_packets(rhport, epnum, dir);
        } else if (distance == 0 || distance > PORT_ISO_FRAME_MASK / 2u) {
          // A preparation window was missed before the endpoint was armed.
          // Discard that IN service's reserved FIFO data exactly once, rather
          // than silently delivering old samples in a later service.
          report = true;
        }
      } else if (p->state == PORT_ISO_ARMED) {
        const uint16_t elapsed = (uint16_t)((now - p->target) & PORT_ISO_FRAME_MASK);
        const bool completion_pending = dir == TUSB_DIR_IN ? (dep->intr & DIEPINT_XFRC) != 0 :
                                                               (dwc2->gintsts & GINTSTS_RXFLVL) != 0;
        if (elapsed != 0 && elapsed <= PORT_ISO_FRAME_MASK / 2u && !completion_pending) {
          if (dir == TUSB_DIR_IN) {
            dwc2->diepempmsk &= ~(1u << epnum);
          }
          if (dir == TUSB_DIR_OUT && edpt_is_enabled(dep)) {
            _dcd_data.port_iso_nak |= bit;
            port_iso_request_nak(dwc2);
            p->state = PORT_ISO_OUT_NAK;
          } else if (dir == TUSB_DIR_IN && edpt_is_enabled(dep)) {
            dep->ctl |= EPCTL_SNAK;
            p->state = PORT_ISO_IN_NAK;
          } else {
            p->disabled_seen = true; // The core already cleared EPENA.
            p->state = dir == TUSB_DIR_IN ? PORT_ISO_FLUSH_START : PORT_ISO_DISABLE;
          }
        }
      } else if (p->state == PORT_ISO_IN_NAK) {
        if (p->nak_seen || (dep->intr & DIEPINT_INEPNE) != 0) {
          dep->intr = DIEPINT_INEPNE;
          if (edpt_is_enabled(dep)) {
            dep->ctl |= EPCTL_EPDIS;
            p->state = PORT_ISO_DISABLE;
          } else {
            p->disabled_seen = true;
            p->state = PORT_ISO_FLUSH_START;
          }
        }
      } else if (p->state == PORT_ISO_OUT_NAK) {
        if ((dwc2->gintsts & GINTSTS_BOUTNAKEFF) != 0) {
          if (edpt_is_enabled(dep)) {
            dep->ctl |= EPCTL_SNAK | EPCTL_EPDIS;
          } else {
            p->disabled_seen = true;
          }
          p->state = PORT_ISO_DISABLE;
        } else {
          port_iso_request_nak(dwc2);
        }
      } else if (p->state == PORT_ISO_DISABLE) {
        if ((p->disabled_seen || (dep->intr & DIEPINT_EPDISD) != 0) &&
            (dir != TUSB_DIR_OUT || (dwc2->gintsts & GINTSTS_RXFLVL) == 0)) {
          dep->intr = DIEPINT_EPDISD;
          if (dir == TUSB_DIR_IN) {
            p->state = PORT_ISO_FLUSH_START;
          } else {
            report = true;
          }
        }
      } else if (p->state == PORT_ISO_FLUSH_START) {
        const uint32_t reset = dwc2->grstctl;
        if ((reset & GRSTCTL_AHBIDL) != 0 && (reset & 0x3fu) == 0) {
          dwc2->grstctl = GRSTCTL_TXFFLSH | ((uint32_t)epnum << GRSTCTL_TXFNUM_Pos);
          p->state = PORT_ISO_FLUSH;
        }
      } else if (p->state == PORT_ISO_FLUSH && (dwc2->grstctl & GRSTCTL_TXFFLSH) == 0) {
        report = true;
      }
      if (report) {
        if (p->completed) {
          result = XFER_RESULT_SUCCESS;
          bytes = p->completed_bytes;
        } else if (p->phase_known) {
          if (++p->misses >= 3) {
            // A host may restart its schedule without an ALT transition.
            // One missed service retains phase; repeated misses reacquire it.
            p->phase_known = false;
            p->probe_phase = (uint8_t)((p->phase + 1u) & (xfer->interval - 1u));
            p->misses = 0;
          }
        } else {
          p->probe_phase = (uint8_t)((p->probe_phase + 1u) & (xfer->interval - 1u));
        }
        if (!p->completed && dir == TUSB_DIR_IN && xfer->ff != NULL) {
          const uint16_t remaining = p->fifo_reserved - p->fifo_consumed;
          tu_fifo_advance_read_pointer(xfer->ff, tu_min16(remaining, tu_fifo_count(xfer->ff)));
        }
        p->state = PORT_ISO_IDLE;
        p->completed = false;
        p->rx_phase_valid = false;
        _dcd_data.port_iso_work &= ~bit;
        port_iso_release_nak(dwc2, bit);
        port_iso_sof_update(dwc2);
      }
      usbd_spin_unlock(true);
      if (report) {
        // No old-request mutations after this reentrant callback.
        dcd_event_xfer_complete(rhport, epnum | (dir ? TUSB_DIR_IN_MASK : 0), bytes, result, true);
      }
    }
  }
}
