/****************************************************************************
 * apps/testing/ostest/smp_terminate.c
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
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdio.h>

#include "ostest.h"

#ifdef CONFIG_SMP

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* A thread that runs on another CPU when it is ended is taken off that CPU
 * in an interrupt there.  The interrupt can switch to another task as well
 * (the caller, woken when the call is done): repeat it so that both happen
 * together.
 */

#define NROUNDS 100

/****************************************************************************
 * Private Data
 ****************************************************************************/

static sem_t g_running;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Keep a CPU busy until the thread is ended */

static void spin(void)
{
  sem_post(&g_running);

  for (; ; )
    {
      sched_yield();
    }
}

#ifndef CONFIG_BUILD_KERNEL
static int spin_task(int argc, FAR char *argv[])
{
  spin();
  return 0;
}
#endif

#ifndef CONFIG_DISABLE_PTHREAD
static FAR void *spin_thread(FAR void *arg)
{
  pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
  spin();
  return NULL;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: smp_terminate_test
 *
 * Description:
 *   End threads that run on another CPU: task_delete() of a task and
 *   asynchronous pthread_cancel() of a thread.  A wrong switch on that CPU
 *   corrupts the context of another task, which usually crashes later.
 *
 ****************************************************************************/

void smp_terminate_test(void)
{
  struct sched_param param;
  int priority;
  int ret;
  int i;

  printf("smp_terminate_test: Test start\n");

  sem_init(&g_running, 0, 0);
  sched_getparam(0, &param);
  priority = param.sched_priority - 1;

#ifndef CONFIG_BUILD_KERNEL
  for (i = 0; i < NROUNDS; i++)
    {
      pid_t pid = task_create("smp_terminate", priority, STACKSIZE,
                              spin_task, NULL);

      if (pid < 0)
        {
          printf("smp_terminate_test: ERROR task_create failed: %d\n",
                 pid);
          ASSERT(false);
        }

      sem_wait(&g_running);
      ret = task_delete(pid);
      if (ret < 0)
        {
          printf("smp_terminate_test: ERROR task_delete failed: %d\n",
                 ret);
          ASSERT(false);
        }
    }

  printf("smp_terminate_test: %d tasks deleted\n", NROUNDS);
#endif

#ifndef CONFIG_DISABLE_PTHREAD
  for (i = 0; i < NROUNDS; i++)
    {
      pthread_attr_t attr;
      pthread_t thread;
      FAR void *result;

      pthread_attr_init(&attr);
      pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
      param.sched_priority = priority;
      pthread_attr_setschedparam(&attr, &param);
      ret = pthread_create(&thread, &attr, spin_thread, NULL);
      pthread_attr_destroy(&attr);
      if (ret != 0)
        {
          printf("smp_terminate_test: ERROR pthread_create failed: %d\n",
                 ret);
          ASSERT(false);
        }

      sem_wait(&g_running);
      pthread_cancel(thread);
      ret = pthread_join(thread, &result);
      if (ret != 0 || result != PTHREAD_CANCELED)
        {
          printf("smp_terminate_test: ERROR pthread_join: %d %p\n",
                 ret, result);
          ASSERT(false);
        }
    }

  printf("smp_terminate_test: %d threads cancelled\n", NROUNDS);
#endif

  sem_destroy(&g_running);
  printf("smp_terminate_test: Test end\n");
}

#endif /* CONFIG_SMP */
