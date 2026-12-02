/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/freertos/FreeRTOS.h
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/* The part of FreeRTOS that the Bluetooth stack uses, on POSIX threads
 * (bluedroid_freertos.c).  Ticks are milliseconds.
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOS_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "esp_attr.h"
#include "esp_bit_defs.h"
#include "freertos/FreeRTOSConfig.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define pdFALSE                   ((BaseType_t)0)
#define pdTRUE                    ((BaseType_t)1)
#define pdFAIL                    pdFALSE
#define pdPASS                    pdTRUE

#define portMAX_DELAY             ((TickType_t)0xffffffffu)
#define portTICK_PERIOD_MS        ((TickType_t)1)
#define pdMS_TO_TICKS(ms)         ((TickType_t)(ms))

#define tskNO_AFFINITY            ((BaseType_t)0x7fffffff)
#define tskIDLE_PRIORITY          ((UBaseType_t)0)

#define pvPortZalloc              zalloc
#define vPortFree                 free

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t TickType_t;
typedef uint8_t StackType_t;

/* A spinlock of ESP-IDF's FreeRTOS; only declared by headers. */

typedef struct
{
  int unused;
} portMUX_TYPE;

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_FREERTOS_H */
