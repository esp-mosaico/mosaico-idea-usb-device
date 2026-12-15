// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <pthread.h>
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define taskENTER_CRITICAL(m) pthread_mutex_lock(m)
#define taskEXIT_CRITICAL(m) pthread_mutex_unlock(m)
#ifndef portENTER_CRITICAL_SAFE
#define portENTER_CRITICAL_SAFE taskENTER_CRITICAL
#define portEXIT_CRITICAL_SAFE taskEXIT_CRITICAL
#endif
typedef int BaseType_t;
#define pdTRUE 1
#define pdPASS 1
#ifndef pdMS_TO_TICKS
#define pdMS_TO_TICKS(ms) (ms)
#endif
