/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/freertos/queue.h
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

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_QUEUE_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_QUEUE_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "freertos/FreeRTOS.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define xQueueCreate              bluedroid_queue_create
#define xQueueSend                bluedroid_queue_send
#define xQueueSendToBack          bluedroid_queue_send
#define xQueueReceive             bluedroid_queue_receive
#define vQueueDelete              bluedroid_queue_delete
#define uxQueueSpacesAvailable    bluedroid_queue_spaces
#define uxQueueMessagesWaiting    bluedroid_queue_waiting

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef struct bluedroid_queue_s *QueueHandle_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

QueueHandle_t bluedroid_queue_create(UBaseType_t length,
                                     UBaseType_t item_size);
BaseType_t bluedroid_queue_send(QueueHandle_t queue, FAR const void *item,
                                TickType_t ticks);
BaseType_t bluedroid_queue_receive(QueueHandle_t queue, FAR void *item,
                                   TickType_t ticks);
void bluedroid_queue_delete(QueueHandle_t queue);
UBaseType_t bluedroid_queue_spaces(QueueHandle_t queue);
UBaseType_t bluedroid_queue_waiting(QueueHandle_t queue);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_FREERTOS_QUEUE_H */
