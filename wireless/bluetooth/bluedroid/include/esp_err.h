/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/include/esp_err.h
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

/* The error codes of ESP-IDF that the Bluetooth stack uses. */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_ESP_ERR_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_ESP_ERR_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define ESP_OK                    0
#define ESP_FAIL                  -1

#define ESP_ERR_NO_MEM            0x101
#define ESP_ERR_INVALID_ARG       0x102
#define ESP_ERR_INVALID_STATE     0x103
#define ESP_ERR_INVALID_SIZE      0x104
#define ESP_ERR_NOT_FOUND         0x105
#define ESP_ERR_NOT_SUPPORTED     0x106
#define ESP_ERR_TIMEOUT           0x107
#define ESP_ERR_NOT_FINISHED      0x10c
#define ESP_ERR_NOT_ALLOWED       0x10d

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef int esp_err_t;

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_INCLUDE_ESP_ERR_H */
