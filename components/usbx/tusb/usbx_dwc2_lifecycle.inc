// SPDX-License-Identifier: MIT
// Included by the checked private common.c. Only lifecycle waits use this.
#if PORT_USB_FULL_REINIT
#include "esp_timer.h"

#define PORT_DWC2_LIFECYCLE_TIMEOUT_US 10000
static int port_lifecycle_error;

void port_dwc2_lifecycle_begin(void) { port_lifecycle_error = 0; }
int port_dwc2_lifecycle_error(void) { return port_lifecycle_error; }

static bool port_lifecycle_wait(volatile uint32_t* reg, uint32_t mask,
                                uint32_t wanted, int error) {
  const int64_t start = esp_timer_get_time();
  while ((*reg & mask) != wanted) {
    if (esp_timer_get_time() - start >= PORT_DWC2_LIFECYCLE_TIMEOUT_US) {
      if (port_lifecycle_error == 0) port_lifecycle_error = error;
      return false;
    }
  }
  return true;
}

static bool port_lifecycle_reset(dwc2_regs_t* dwc2) {
  if (!port_lifecycle_wait(&dwc2->grstctl, GRSTCTL_AHBIDL, GRSTCTL_AHBIDL, 1)) return false;
  const uint32_t revision = dwc2->gsnpsid;
  dwc2->grstctl |= GRSTCTL_CSRST;
  if ((revision & DWC2_CORE_REV_MASK) < (DWC2_CORE_REV_4_20a & DWC2_CORE_REV_MASK)) {
    if (!port_lifecycle_wait(&dwc2->grstctl, GRSTCTL_CSRST, 0, 2)) return false;
  } else {
    if (!port_lifecycle_wait(&dwc2->grstctl, GRSTCTL_CSRST_DONE, GRSTCTL_CSRST_DONE, 3)) return false;
    dwc2->grstctl = (dwc2->grstctl & ~GRSTCTL_CSRST) | GRSTCTL_CSRST_DONE;
  }
  return port_lifecycle_wait(&dwc2->grstctl, GRSTCTL_AHBIDL, GRSTCTL_AHBIDL, 4);
}

static bool port_lifecycle_flush(dwc2_regs_t* dwc2, uint32_t command, uint32_t mask, int error) {
  if (!port_lifecycle_wait(&dwc2->grstctl, GRSTCTL_AHBIDL, GRSTCTL_AHBIDL, error)) return false;
  dwc2->grstctl = command;
  return port_lifecycle_wait(&dwc2->grstctl, mask, 0, error);
}
#endif
