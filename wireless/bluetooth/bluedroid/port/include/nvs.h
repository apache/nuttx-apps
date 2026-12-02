/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/nvs.h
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

/* ESP-IDF's key/value store (NVS), kept in files under
 * CONFIG_BLUEDROID_STORAGE_PATH: one directory per namespace, one file
 * per key (bluedroid_nvs.c).
 */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_NVS_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_NVS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define nvs_open                  bluedroid_nvs_open
#define nvs_close                 bluedroid_nvs_close
#define nvs_get_blob              bluedroid_nvs_get_blob
#define nvs_set_blob              bluedroid_nvs_set_blob
#define nvs_erase_key             bluedroid_nvs_erase_key
#define nvs_erase_all             bluedroid_nvs_erase_all
#define nvs_commit                bluedroid_nvs_commit

#define NVS_KEY_NAME_MAX_SIZE     16
#define NVS_NS_NAME_MAX_SIZE      NVS_KEY_NAME_MAX_SIZE

#define ESP_ERR_NVS_BASE              0x1100
#define ESP_ERR_NVS_NOT_INITIALIZED   (ESP_ERR_NVS_BASE + 0x01)
#define ESP_ERR_NVS_NOT_FOUND         (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_READ_ONLY         (ESP_ERR_NVS_BASE + 0x04)
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE  (ESP_ERR_NVS_BASE + 0x05)
#define ESP_ERR_NVS_INVALID_NAME      (ESP_ERR_NVS_BASE + 0x06)
#define ESP_ERR_NVS_INVALID_HANDLE    (ESP_ERR_NVS_BASE + 0x07)
#define ESP_ERR_NVS_KEY_TOO_LONG      (ESP_ERR_NVS_BASE + 0x09)
#define ESP_ERR_NVS_INVALID_LENGTH    (ESP_ERR_NVS_BASE + 0x0c)

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef uint32_t nvs_handle_t;

typedef enum
{
  NVS_READONLY,
  NVS_READWRITE
} nvs_open_mode_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

esp_err_t bluedroid_nvs_open(FAR const char *name, nvs_open_mode_t mode,
                             FAR nvs_handle_t *out);
void bluedroid_nvs_close(nvs_handle_t handle);
esp_err_t bluedroid_nvs_get_blob(nvs_handle_t handle, FAR const char *key,
                                 FAR void *value, FAR size_t *length);
esp_err_t bluedroid_nvs_set_blob(nvs_handle_t handle, FAR const char *key,
                                 FAR const void *value, size_t length);
esp_err_t bluedroid_nvs_erase_key(nvs_handle_t handle, FAR const char *key);
esp_err_t bluedroid_nvs_erase_all(nvs_handle_t handle);
esp_err_t bluedroid_nvs_commit(nvs_handle_t handle);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_NVS_H */
