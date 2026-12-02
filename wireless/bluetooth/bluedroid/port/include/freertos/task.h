/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/freertos/task.h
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

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_TASK_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_TASK_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "freertos/FreeRTOS.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define xTaskCreatePinnedToCore       bluedroid_task_create
#define xTaskCreateStaticPinnedToCore bluedroid_task_create_static
#define vTaskDelete                   bluedroid_task_delete
#define vTaskDelay                    bluedroid_task_delay
#define vTaskSuspend                  bluedroid_task_suspend
#define vTaskPrioritySet              bluedroid_task_set_priority
#define pcTaskGetName                 bluedroid_task_get_name
#define eTaskGetState                 bluedroid_task_get_state
#define xTaskGetCurrentTaskHandle     bluedroid_task_self

#define xTaskCreate(entry, name, stack, arg, prio, task) \
  bluedroid_task_create(entry, name, stack, arg, prio, task, tskNO_AFFINITY)

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef struct bluedroid_task_s *TaskHandle_t;
typedef CODE void (*TaskFunction_t)(FAR void *arg);

typedef enum
{
  eRunning,
  eReady,
  eBlocked,
  eSuspended,
  eDeleted,
  eInvalid
} eTaskState;

typedef struct
{
  FAR void *unused;
} StaticTask_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

BaseType_t bluedroid_task_create(TaskFunction_t entry,
                                 FAR const char *name,
                                 uint32_t stack_size, FAR void *arg,
                                 UBaseType_t priority,
                                 FAR TaskHandle_t *task, BaseType_t core);
TaskHandle_t bluedroid_task_create_static(TaskFunction_t entry,
                                          FAR const char *name,
                                          uint32_t stack_size, FAR void *arg,
                                          UBaseType_t priority,
                                          FAR StackType_t *stack,
                                          FAR StaticTask_t *tcb,
                                          BaseType_t core);
void bluedroid_task_delete(TaskHandle_t task);
void bluedroid_task_delay(TickType_t ticks);
void bluedroid_task_suspend(TaskHandle_t task);
void bluedroid_task_set_priority(TaskHandle_t task, UBaseType_t priority);
FAR char *bluedroid_task_get_name(TaskHandle_t task);
eTaskState bluedroid_task_get_state(TaskHandle_t task);
TaskHandle_t bluedroid_task_self(void);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_TASK_H */
