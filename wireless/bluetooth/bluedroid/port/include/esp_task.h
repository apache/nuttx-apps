/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/esp_task.h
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

/* Extra stack ESP-IDF adds to its threads (see the port's task creation
 * for how stack sizes are scaled on NuttX).
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TASK_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TASK_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "freertos/FreeRTOS.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TASK_EXTRA_STACK_SIZE     512
#define BT_TASK_EXTRA_STACK_SIZE  TASK_EXTRA_STACK_SIZE

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TASK_H */
