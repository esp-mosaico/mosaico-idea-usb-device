// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
typedef void *TaskHandle_t;
void vTaskDelete(TaskHandle_t);
int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned,TaskHandle_t*,int);
int xPortGetCoreID(void);
TaskHandle_t xTaskGetCurrentTaskHandle(void);
void vTaskDelay(unsigned ticks);
