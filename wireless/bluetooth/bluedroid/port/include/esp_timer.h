/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/esp_timer.h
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

/* One-shot and periodic timers whose callbacks run on one thread
 * (bluedroid_timer.c).
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TIMER_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TIMER_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define esp_timer_create          bluedroid_timer_create
#define esp_timer_start_once      bluedroid_timer_start_once
#define esp_timer_start_periodic  bluedroid_timer_start_periodic
#define esp_timer_stop            bluedroid_timer_stop
#define esp_timer_delete          bluedroid_timer_delete
#define esp_timer_get_time        bluedroid_timer_get_time
#define esp_timer_is_active       bluedroid_timer_is_active

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef struct bluedroid_timer_s *esp_timer_handle_t;
typedef CODE void (*esp_timer_cb_t)(FAR void *arg);

typedef enum
{
  ESP_TIMER_TASK,
  ESP_TIMER_ISR,
  ESP_TIMER_MAX
} esp_timer_dispatch_t;

typedef struct
{
  esp_timer_cb_t callback;
  FAR void *arg;
  esp_timer_dispatch_t dispatch_method;
  FAR const char *name;
  bool skip_unhandled_events;
} esp_timer_create_args_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

esp_err_t bluedroid_timer_create(FAR const esp_timer_create_args_t *args,
                                 FAR esp_timer_handle_t *out);
esp_err_t bluedroid_timer_start_once(esp_timer_handle_t timer,
                                     uint64_t timeout_us);
esp_err_t bluedroid_timer_start_periodic(esp_timer_handle_t timer,
                                         uint64_t period_us);
esp_err_t bluedroid_timer_stop(esp_timer_handle_t timer);
esp_err_t bluedroid_timer_delete(esp_timer_handle_t timer);
int64_t bluedroid_timer_get_time(void);
bool bluedroid_timer_is_active(esp_timer_handle_t timer);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_TIMER_H */
