// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_err.h"
typedef void *usb_phy_handle_t;
typedef struct {int controller,otg_mode,target,otg_speed;} usb_phy_config_t;
#define USB_PHY_CTRL_OTG 0
#define USB_OTG_MODE_DEVICE 0
#define USB_PHY_TARGET_UTMI 0
#define USB_PHY_SPEED_HIGH 0
esp_err_t usb_new_phy(const usb_phy_config_t *,usb_phy_handle_t *);
esp_err_t usb_del_phy(usb_phy_handle_t);
