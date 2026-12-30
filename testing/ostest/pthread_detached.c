/****************************************************************************
 * apps/testing/ostest/pthread_detached.c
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

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Limit of the wait for the end of the thread: 500 x 10 ms */

#define END_POLLS     500
#define END_POLL_USEC (10 * 1000)

/****************************************************************************
 * Private Data
 ****************************************************************************/

static sem_t g_exit_sem;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: detached_thread
 ****************************************************************************/

static FAR void *detached_thread(FAR void *arg)
{
  while (sem_wait(&g_exit_sem) < 0 && errno == EINTR);

  return NULL;
}

/****************************************************************************
 * Name: check_detached
 ****************************************************************************/

static void check_detached(pthread_t thread, FAR const char *state,
                           int expected)
{
  int ret;

  ret = pthread_detach(thread);
  if (ret != expected)
    {
      printf("pthread_detached_test: ERROR %s: pthread_detach=%d not %d\n",
             state, ret, expected);
      ASSERT(false);
    }

  ret = pthread_join(thread, NULL);
  if (ret != expected)
    {
      printf("pthread_detached_test: ERROR %s: pthread_join=%d not %d\n",
             state, ret, expected);
      ASSERT(false);
    }

  printf("pthread_detached_test: %s: OK\n", state);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: pthread_detached_test
 *
 * Description:
 *   Use the ID of a detached thread in pthread_detach() and pthread_join():
 *   EINVAL while the thread is alive, ESRCH after it ended.
 *
 ****************************************************************************/

void pthread_detached_test(void)
{
  pthread_attr_t attr;
  pthread_t thread;
  int ret;
  int i;

  sem_init(&g_exit_sem, 0, 0);

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, STACKSIZE);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

  ret = pthread_create(&thread, &attr, detached_thread, NULL);
  pthread_attr_destroy(&attr);
  if (ret != 0)
    {
      printf("pthread_detached_test: ERROR pthread_create=%d\n", ret);
      ASSERT(false);
      sem_destroy(&g_exit_sem);
      return;
    }

  /* The thread cannot end before the post */

  check_detached(thread, "alive", EINVAL);
  sem_post(&g_exit_sem);

  /* Wait until the thread is gone */

  for (i = 0; i < END_POLLS && pthread_kill(thread, 0) == 0; i++)
    {
      usleep(END_POLL_USEC);
    }

  check_detached(thread, "ended", ESRCH);
  sem_destroy(&g_exit_sem);
}
