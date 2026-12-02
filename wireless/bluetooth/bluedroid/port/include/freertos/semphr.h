/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/freertos/semphr.h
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

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_SEMPHR_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_SEMPHR_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define xSemaphoreCreateBinary()  bluedroid_sem_create(BLUEDROID_SEM_COUNTING, 1, 0)
#define xSemaphoreCreateCounting(max, init) \
  bluedroid_sem_create(BLUEDROID_SEM_COUNTING, max, init)
#define xSemaphoreCreateMutex()   bluedroid_sem_create(BLUEDROID_SEM_MUTEX, 1, 1)
#define xSemaphoreCreateRecursiveMutex() \
  bluedroid_sem_create(BLUEDROID_SEM_RECURSIVE, 1, 1)
#define xSemaphoreCreateRecursiveMutexStatic(buffer) \
  ((void)(buffer), bluedroid_sem_create(BLUEDROID_SEM_RECURSIVE, 1, 1))
#define xSemaphoreTake            bluedroid_sem_take
#define xSemaphoreGive            bluedroid_sem_give
#define xSemaphoreTakeRecursive   bluedroid_sem_take
#define xSemaphoreGiveRecursive   bluedroid_sem_give
#define vSemaphoreDelete          bluedroid_sem_delete

#define BLUEDROID_SEM_COUNTING    0
#define BLUEDROID_SEM_MUTEX       1
#define BLUEDROID_SEM_RECURSIVE   2

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef struct bluedroid_sem_s *SemaphoreHandle_t;

typedef struct
{
  FAR void *unused;
} StaticSemaphore_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

SemaphoreHandle_t bluedroid_sem_create(int type, UBaseType_t max,
                                       UBaseType_t initial);
BaseType_t bluedroid_sem_take(SemaphoreHandle_t sem, TickType_t ticks);
BaseType_t bluedroid_sem_give(SemaphoreHandle_t sem);
void bluedroid_sem_delete(SemaphoreHandle_t sem);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_SEMPHR_H */
