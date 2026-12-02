/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/include/esp_log.h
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

/* The log of ESP-IDF, written to the system log (bluedroid_log.c). */

#ifndef __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_LOG_H
#define __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_LOG_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include <nuttx/compiler.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define esp_log_write               bluedroid_log_write
#define esp_log_timestamp           bluedroid_log_timestamp
#define esp_log_buffer_hex_internal bluedroid_log_hex

#define LOG_COLOR_E
#define LOG_COLOR_W
#define LOG_COLOR_I
#define LOG_COLOR_D
#define LOG_COLOR_V
#define LOG_RESET_COLOR

#define LOG_FORMAT(letter, format) \
  #letter " (%" PRIu32 ") %s: " format "\n"

#define ESP_LOG_LEVEL(level, tag, format, ...) \
  do \
    { \
      if ((level) <= BLUEDROID_LOG_LEVEL) \
        { \
          bluedroid_log_write(level, tag, format, ##__VA_ARGS__); \
        } \
    } \
  while (0)

#define ESP_LOGE(tag, format, ...) \
  ESP_LOG_LEVEL(ESP_LOG_ERROR, tag, LOG_FORMAT(E, format), \
                bluedroid_log_timestamp(), tag, ##__VA_ARGS__)
#define ESP_LOGW(tag, format, ...) \
  ESP_LOG_LEVEL(ESP_LOG_WARN, tag, LOG_FORMAT(W, format), \
                bluedroid_log_timestamp(), tag, ##__VA_ARGS__)
#define ESP_LOGI(tag, format, ...) \
  ESP_LOG_LEVEL(ESP_LOG_INFO, tag, LOG_FORMAT(I, format), \
                bluedroid_log_timestamp(), tag, ##__VA_ARGS__)
#define ESP_LOGD(tag, format, ...) \
  ESP_LOG_LEVEL(ESP_LOG_DEBUG, tag, LOG_FORMAT(D, format), \
                bluedroid_log_timestamp(), tag, ##__VA_ARGS__)
#define ESP_LOGV(tag, format, ...) \
  ESP_LOG_LEVEL(ESP_LOG_VERBOSE, tag, LOG_FORMAT(V, format), \
                bluedroid_log_timestamp(), tag, ##__VA_ARGS__)

/* The stack's trace level (0 none ... 6 verbose) as an ESP-IDF level */

#if CONFIG_BLUEDROID_TRACE_LEVEL >= 6
#  define BLUEDROID_LOG_LEVEL     ESP_LOG_VERBOSE
#elif CONFIG_BLUEDROID_TRACE_LEVEL >= 5
#  define BLUEDROID_LOG_LEVEL     ESP_LOG_DEBUG
#elif CONFIG_BLUEDROID_TRACE_LEVEL >= 3
#  define BLUEDROID_LOG_LEVEL     ESP_LOG_INFO
#else
#  define BLUEDROID_LOG_LEVEL     CONFIG_BLUEDROID_TRACE_LEVEL
#endif

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef enum
{
  ESP_LOG_NONE,
  ESP_LOG_ERROR,
  ESP_LOG_WARN,
  ESP_LOG_INFO,
  ESP_LOG_DEBUG,
  ESP_LOG_VERBOSE,
  ESP_LOG_MAX
} esp_log_level_t;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

void bluedroid_log_write(esp_log_level_t level, FAR const char *tag,
                         FAR const char *format, ...) printf_like(3, 4);
uint32_t bluedroid_log_timestamp(void);
void bluedroid_log_hex(FAR const char *tag, FAR const void *buffer,
                       uint16_t len, esp_log_level_t level);

#endif /* __APPS_WIRELESS_BLUETOOTH_BLUEDROID_PORT_INCLUDE_ESP_LOG_H */
