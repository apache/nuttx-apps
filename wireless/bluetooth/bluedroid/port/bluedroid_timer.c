/****************************************************************************
 * apps/wireless/bluetooth/bluedroid/port/bluedroid_timer.c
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

/* ESP-IDF's esp_timer, which the stack's alarms (osi/alarm.c) use: one
 * thread runs the callbacks of the timers that expire, in order.  The
 * thread exists while timers exist: it starts with the first one created
 * and ends when the last one is deleted, as the stack's deinit does.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdlib.h>
#include <syslog.h>
#include <time.h>

#include <nuttx/clock.h>

#include "esp_timer.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct bluedroid_timer_s
{
  FAR struct bluedroid_timer_s *flink;  /* Next in g_armed */
  esp_timer_cb_t callback;
  FAR void *arg;
  uint64_t expiry;                      /* Microseconds, CLOCK_MONOTONIC */
  uint64_t period;                      /* Microseconds; 0 if one-shot */
  bool armed;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static pthread_mutex_t g_timer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_timer_cond;     /* The armed list changed */
static pthread_cond_t g_timer_idle;     /* A callback returned */

/* The armed timers by expiry, and the one whose callback runs */

static FAR struct bluedroid_timer_s *g_armed;
static FAR struct bluedroid_timer_s *g_running;
static pthread_t g_timer_thread;
static unsigned int g_timer_count;      /* Timers that exist */
static bool g_timer_started;            /* The thread runs */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint64_t now_us(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return clock_time2usec(&ts);
}

static void timer_insert(FAR struct bluedroid_timer_s *timer)
{
  FAR struct bluedroid_timer_s **pp;

  for (pp = &g_armed; *pp != NULL; pp = &(*pp)->flink)
    {
      if ((*pp)->expiry > timer->expiry)
        {
          break;
        }
    }

  timer->flink = *pp;
  *pp          = timer;
  timer->armed = true;
}

static void timer_remove(FAR struct bluedroid_timer_s *timer)
{
  FAR struct bluedroid_timer_s **pp;

  for (pp = &g_armed; *pp != NULL; pp = &(*pp)->flink)
    {
      if (*pp == timer)
        {
          *pp = timer->flink;
          break;
        }
    }

  timer->flink = NULL;
  timer->armed = false;
}

static FAR void *timer_main(FAR void *arg)
{
  FAR struct bluedroid_timer_s *timer;
  struct timespec abstime;
  struct timespec delay;
  esp_timer_cb_t callback;
  FAR void *cbarg;
  uint64_t now;

  UNUSED(arg);

  pthread_mutex_lock(&g_timer_lock);
  while (g_timer_count > 0)
    {
      timer = g_armed;
      if (timer == NULL)
        {
          pthread_cond_wait(&g_timer_cond, &g_timer_lock);
          continue;
        }

      now = now_us();
      if (timer->expiry > now)
        {
          clock_gettime(CLOCK_MONOTONIC, &abstime);
          clock_usec2time(&delay, timer->expiry - now);
          clock_timespec_add(&abstime, &delay, &abstime);
          pthread_cond_timedwait(&g_timer_cond, &g_timer_lock, &abstime);
          continue;
        }

      timer_remove(timer);
      if (timer->period > 0)
        {
          timer->expiry += timer->period;
          if (timer->expiry < now)
            {
              timer->expiry = now + timer->period;
            }

          timer_insert(timer);
        }

      callback  = timer->callback;
      cbarg     = timer->arg;
      g_running = timer;
      pthread_mutex_unlock(&g_timer_lock);

      callback(cbarg);

      pthread_mutex_lock(&g_timer_lock);
      g_running = NULL;
      pthread_cond_broadcast(&g_timer_idle);
    }

  g_timer_started = false;
  pthread_mutex_unlock(&g_timer_lock);
  return NULL;
}

/* Called with g_timer_lock held */

static int timer_start_thread(void)
{
  struct sched_param param;
  pthread_condattr_t cattr;
  pthread_attr_t attr;
  int ret;

  pthread_condattr_init(&cattr);
  pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
  pthread_cond_init(&g_timer_cond, &cattr);
  pthread_cond_init(&g_timer_idle, NULL);
  pthread_condattr_destroy(&cattr);

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, CONFIG_BLUEDROID_STACKSIZE_MIN);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  param.sched_priority = CONFIG_BLUEDROID_PRIORITY - 1;
  pthread_attr_setschedparam(&attr, &param);

  ret = pthread_create(&g_timer_thread, &attr, timer_main, NULL);
  pthread_attr_destroy(&attr);
  if (ret != 0)
    {
      syslog(LOG_ERR, "bluedroid: cannot create the timer thread: %d\n",
             ret);
      return ret;
    }

  pthread_setname_np(g_timer_thread, "bt_timer");
  g_timer_started = true;
  return 0;
}

static esp_err_t timer_start(esp_timer_handle_t timer, uint64_t timeout,
                             uint64_t period)
{
  esp_err_t err = ESP_OK;

  if (timer == NULL)
    {
      return ESP_ERR_INVALID_ARG;
    }

  pthread_mutex_lock(&g_timer_lock);
  if (timer->armed)
    {
      err = ESP_ERR_INVALID_STATE;
    }
  else
    {
      timer->expiry = now_us() + timeout;
      timer->period = period;
      timer_insert(timer);
      pthread_cond_signal(&g_timer_cond);
    }

  pthread_mutex_unlock(&g_timer_lock);
  return err;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

esp_err_t bluedroid_timer_create(FAR const esp_timer_create_args_t *args,
                                 FAR esp_timer_handle_t *out)
{
  FAR struct bluedroid_timer_s *timer;

  if (args == NULL || args->callback == NULL || out == NULL)
    {
      return ESP_ERR_INVALID_ARG;
    }

  timer = calloc(1, sizeof(*timer));
  if (timer == NULL)
    {
      return ESP_ERR_NO_MEM;
    }

  timer->callback = args->callback;
  timer->arg      = args->arg;

  pthread_mutex_lock(&g_timer_lock);
  if (!g_timer_started && timer_start_thread() != 0)
    {
      pthread_mutex_unlock(&g_timer_lock);
      free(timer);
      return ESP_ERR_NO_MEM;
    }

  g_timer_count++;
  pthread_mutex_unlock(&g_timer_lock);

  *out = timer;
  return ESP_OK;
}

esp_err_t bluedroid_timer_start_once(esp_timer_handle_t timer,
                                     uint64_t timeout_us)
{
  return timer_start(timer, timeout_us, 0);
}

esp_err_t bluedroid_timer_start_periodic(esp_timer_handle_t timer,
                                         uint64_t period_us)
{
  if (period_us == 0)
    {
      return ESP_ERR_INVALID_ARG;
    }

  return timer_start(timer, period_us, period_us);
}

esp_err_t bluedroid_timer_stop(esp_timer_handle_t timer)
{
  esp_err_t err = ESP_OK;

  if (timer == NULL)
    {
      return ESP_ERR_INVALID_ARG;
    }

  pthread_mutex_lock(&g_timer_lock);
  if (timer->armed)
    {
      timer_remove(timer);
      pthread_cond_signal(&g_timer_cond);
    }
  else
    {
      err = ESP_ERR_INVALID_STATE;
    }

  pthread_mutex_unlock(&g_timer_lock);
  return err;
}

/* As in ESP-IDF, an armed timer cannot be deleted.  Unlike there, deleting
 * a timer whose callback is running waits for the callback to return,
 * unless the callback itself deletes it.
 */

esp_err_t bluedroid_timer_delete(esp_timer_handle_t timer)
{
  if (timer == NULL)
    {
      return ESP_ERR_INVALID_ARG;
    }

  pthread_mutex_lock(&g_timer_lock);
  if (timer->armed)
    {
      pthread_mutex_unlock(&g_timer_lock);
      return ESP_ERR_INVALID_STATE;
    }

  while (g_running == timer &&
         !pthread_equal(pthread_self(), g_timer_thread))
    {
      pthread_cond_wait(&g_timer_idle, &g_timer_lock);
    }

  g_timer_count--;
  pthread_cond_signal(&g_timer_cond);
  pthread_mutex_unlock(&g_timer_lock);

  free(timer);
  return ESP_OK;
}

int64_t bluedroid_timer_get_time(void)
{
  return now_us();
}

bool bluedroid_timer_is_active(esp_timer_handle_t timer)
{
  bool armed;

  pthread_mutex_lock(&g_timer_lock);
  armed = timer->armed;
  pthread_mutex_unlock(&g_timer_lock);
  return armed;
}
