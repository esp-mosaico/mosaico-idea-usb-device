// SPDX-License-Identifier: MIT
// Private state for PORT's pinned DWC2 Slave-mode long ISO data scheduler.
#pragma once

enum {
  PORT_ISO_IDLE, PORT_ISO_WAIT, PORT_ISO_ARMED, PORT_ISO_OUT_NAK, PORT_ISO_IN_NAK,
  PORT_ISO_DISABLE, PORT_ISO_FLUSH_START, PORT_ISO_FLUSH
};

typedef struct {
  uint32_t epoch;
  uint16_t target;
  uint16_t completed_bytes;
  uint16_t fifo_reserved;
  uint16_t fifo_consumed;
  uint8_t state;
  uint8_t phase;
  uint8_t probe_phase;
  uint8_t rx_phase;
  uint8_t misses;
  bool eligible;
  bool phase_known;
  bool rx_phase_valid;
  bool completed;
  bool disabled_seen;
  bool nak_seen;
} port_iso_xfer_t;

#define PORT_ISO_FRAME_MASK 0x3fffu
