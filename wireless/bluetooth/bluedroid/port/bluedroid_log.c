/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/bluedroid_log.c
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

/* ESP-IDF's log, as the stack's traces call it, to the system log. */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stdarg.h>
#include <stdio.h>
#include <syslog.h>
#include <time.h>
#include <sys/param.h>

#include <nuttx/clock.h>

#include "esp_log.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int log_priority(esp_log_level_t level)
{
  switch (level)
    {
      case ESP_LOG_ERROR:
        return LOG_ERR;

      case ESP_LOG_WARN:
        return LOG_WARNING;

      case ESP_LOG_INFO:
        return LOG_INFO;

      default:
        return LOG_DEBUG;
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void bluedroid_log_write(esp_log_level_t level, FAR const char *tag,
                         FAR const char *format, ...)
{
  va_list ap;

  UNUSED(tag);

  va_start(ap, format);
  vsyslog(log_priority(level), format, ap);
  va_end(ap);
}

/* Milliseconds since boot, wrapping around as a 32-bit count */

uint32_t bluedroid_log_timestamp(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return clock_time2usec(&ts) / USEC_PER_MSEC;
}

void bluedroid_log_hex(FAR const char *tag, FAR const void *buffer,
                       uint16_t len, esp_log_level_t level)
{
  FAR const uint8_t *p = buffer;
  char line[16 * 3 + 1];
  int i;

  while (len > 0)
    {
      int n = MIN(len, 16);

      for (i = 0; i < n; i++)
        {
          snprintf(&line[i * 3], 4, "%02x ", p[i]);
        }

      syslog(log_priority(level), "%s: %s\n", tag, line);
      p   += n;
      len -= n;
    }
}
