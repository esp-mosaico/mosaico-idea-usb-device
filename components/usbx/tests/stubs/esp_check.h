// SPDX-License-Identifier: Apache-2.0
#pragma once
#define ESP_RETURN_ON_ERROR(e,...) do{esp_err_t r_=(e);if(r_!=ESP_OK)return r_;}while(0)
#define ESP_RETURN_ON_FALSE(c,e,...) do{if(!(c))return(e);}while(0)
