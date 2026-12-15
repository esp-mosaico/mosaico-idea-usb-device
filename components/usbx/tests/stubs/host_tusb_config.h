// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "tusb_config.h"
#undef CFG_TUSB_OS
#define CFG_TUSB_OS OPT_OS_NONE
#undef ESP_PLATFORM
#define CFG_TUD_ENDPPOINT_MAX 8
