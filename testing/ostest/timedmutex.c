/****************************************************************************
 * apps/testing/ostest/timedmutex.c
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

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define MUTEX_PRIORITY (PRIORITY - 1)

/****************************************************************************
 * Private Data
 ****************************************************************************/

struct timedwait_arg_s
{
  FAR pthread_mutex_t *mutex;
  FAR const clockid_t *clockid;
  unsigned int timeout_ms;
  int result;
};

static DEFINE_PER_CPU_BSS_BMP(pthread_mutex_t, g_mutex);

#define g_mutex this_cpu_var_bmp(g_mutex)
static DEFINE_PER_CPU_BSS_BMP(int, g_result);
#define g_result this_cpu_var_bmp(g_result)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void *timedwait_thread(FAR void *parameter)
{
  FAR struct timedwait_arg_s *arg = parameter;
  struct timespec abstime;

  clock_gettime(arg->clockid ? *arg->clockid : CLOCK_REALTIME, &abstime);
  abstime.tv_sec += arg->timeout_ms / 1000;
  abstime.tv_nsec += (arg->timeout_ms % 1000) * 1000000;
  if (abstime.tv_nsec >= 1000000000)
    {
      abstime.tv_sec++;
      abstime.tv_nsec -= 1000000000;
    }

  if (arg->clockid != NULL)
    {
      arg->result = pthread_mutex_clocklock(arg->mutex, *arg->clockid,
                                            &abstime);
    }
  else
    {
      arg->result = pthread_mutex_timedlock(arg->mutex, &abstime);
    }

  if (arg->result == 0)
    {
      pthread_mutex_unlock(arg->mutex);
    }

  return NULL;
}

static void create_timedwaiter(FAR pthread_t *thread,
                               FAR struct timedwait_arg_s *arg)
{
  int status = pthread_create(thread, NULL, timedwait_thread, arg);

  ASSERT(status == 0);
}

static void *thread_func(FAR void *parameter)
{
  struct timespec ts;
  int status;

  printf("pthread:  Started\n");

  for (; ; )
    {
      printf("pthread:  Waiting for lock or timeout\n");

      /* Get the current time */

      status = clock_gettime(CLOCK_REALTIME, &ts);
      if (status < 0)
        {
          int errcode = errno;

          fprintf(stderr, "pthread: "
                  "ERROR clock_gettime() failed: %d\n", errcode);
          ASSERT(false);
          g_result = errcode;
          break;
        }

      /* Get a time two seconds in the future (we presume that we cannot be
       * blocked for two seconds here!)
       */

      ts.tv_sec += 2;

      /* Now wait until either we get the lock or until the timeout occurs */

      status = pthread_mutex_timedlock(&g_mutex, &ts);
      if (status != 0)
        {
          if (status == ETIMEDOUT)
            {
              printf("pthread:  Got the timeout.  Terminating\n");
            }
          else
            {
              fprintf(stderr,
                      "pthread: ERROR pthread_mutex_timedlock() failed: %d, "
                      "abs timeout: { sec=%llu  nsec=%llu }\n",
                      status, (unsigned long long)ts.tv_sec,
                      (unsigned long long)ts.tv_nsec);
              ASSERT(false);
            }

          g_result = status;
          break;
        }

      printf("pthread:  Got the lock\n");

      /* Release the lock and wait a bit in case the main thread wants it. */

      pthread_mutex_unlock(&g_mutex);
      usleep(50 * 1000);
    }

  return NULL;
}

static void timedmutex_timeout_regression_test(FAR const clockid_t *clockid)
{
  struct timedwait_arg_s short_wait;
  struct timedwait_arg_s long_wait;
  pthread_mutex_t mutex;
  pthread_t short_thread;
  pthread_t long_thread;
  int status;

  /* A mutex must remain usable after its only waiter times out.  This
   * verifies that the mutex blocking bit is cleared with the empty wait
   * queue.
   */

  status = pthread_mutex_init(&mutex, NULL);
  ASSERT(status == 0);
  status = pthread_mutex_lock(&mutex);
  ASSERT(status == 0);

  short_wait.clockid = clockid;
  short_wait.mutex = &mutex;
  short_wait.timeout_ms = 200;
  short_wait.result = -1;
  create_timedwaiter(&short_thread, &short_wait);

  status = pthread_join(short_thread, NULL);
  ASSERT(status == 0);
  ASSERT(short_wait.result == ETIMEDOUT);

  status = pthread_mutex_unlock(&mutex);
  ASSERT(status == 0);
  status = pthread_mutex_trylock(&mutex);
  ASSERT(status == 0);
  if (status == 0)
    {
      pthread_mutex_unlock(&mutex);
    }

  status = pthread_mutex_destroy(&mutex);
  ASSERT(status == 0);

  /* If one of two waiters times out, the blocking bit must remain set for
   * the other waiter.  Unlocking the mutex must then transfer ownership to
   * that remaining waiter.
   */

  status = pthread_mutex_init(&mutex, NULL);
  ASSERT(status == 0);
  status = pthread_mutex_lock(&mutex);
  ASSERT(status == 0);

  short_wait.clockid = clockid;
  short_wait.mutex = &mutex;
  short_wait.timeout_ms = 200;
  short_wait.result = -1;
  long_wait.clockid = clockid;
  long_wait.mutex = &mutex;
  long_wait.timeout_ms = 2000;
  long_wait.result = -1;

  create_timedwaiter(&short_thread, &short_wait);
  create_timedwaiter(&long_thread, &long_wait);

  status = pthread_join(short_thread, NULL);
  ASSERT(status == 0);
  ASSERT(short_wait.result == ETIMEDOUT);

  status = pthread_mutex_unlock(&mutex);
  ASSERT(status == 0);

  status = pthread_join(long_thread, NULL);
  ASSERT(status == 0);
  ASSERT(long_wait.result == 0);

  status = pthread_mutex_trylock(&mutex);
  ASSERT(status == 0);
  if (status == 0)
    {
      pthread_mutex_unlock(&mutex);
    }

  status = pthread_mutex_destroy(&mutex);
  ASSERT(status == 0);

  printf("timedmutex regression test: PASSED\n");
}

static void clocklock_test(void)
{
  const clockid_t realtime = CLOCK_REALTIME;
  const clockid_t monotonic = CLOCK_MONOTONIC;
  struct timespec expired;
  pthread_mutex_t mutex;
  int status;

  status = pthread_mutex_init(&mutex, NULL);
  ASSERT(status == 0);

  /* Reject an unsupported clock without acquiring the mutex. */

  expired.tv_sec = 0;
  expired.tv_nsec = 0;
  status = pthread_mutex_clocklock(&mutex, (clockid_t)-1, &expired);
  ASSERT(status == EINVAL);

  /* An expired deadline must still allow an immediate acquisition. */

  status = pthread_mutex_clocklock(&mutex, monotonic, &expired);
  ASSERT(status == 0);
  status = pthread_mutex_unlock(&mutex);
  ASSERT(status == 0);
  status = pthread_mutex_destroy(&mutex);
  ASSERT(status == 0);

  timedmutex_timeout_regression_test(&realtime);
  timedmutex_timeout_regression_test(&monotonic);
  printf("pthread_mutex_clocklock test: PASSED\n");
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void timedmutex_test(void)
{
  struct sched_param param;
  pthread_attr_t attr;
  pthread_t thread;
#ifdef SDCC
  pthread_addr_t result;
#endif
  int status;

  /* Initialize the mutex */

  printf("mutex_test: Initializing mutex\n");
  pthread_mutex_init(&g_mutex, NULL);

  /* Lock the mutex */

  status = pthread_mutex_lock(&g_mutex);
  if (status != OK)
    {
      fprintf(stderr, "mutex_test: ERROR Failed to get mutex: %d\n", status);
      ASSERT(false);
      goto errout_with_mutex;
    }

  /* Start a thread */

  pthread_attr_init(&attr);
  param.sched_priority = MUTEX_PRIORITY;
  pthread_attr_setschedparam(&attr, &param);

  printf("mutex_test: Starting thread\n");
  status = pthread_create(&thread, &attr, thread_func, (pthread_addr_t)0);
  if (status != 0)
    {
      fprintf(stderr, "mutex_test: ERROR in thread creation: %d\n", status);
      ASSERT(false);
      goto errout_with_lock;
    }

  /* Wait a bit to assure that the thread gets a chance to start */

  usleep(500 * 1000);

  /* Then unlock the mutex.  This should wake up the pthread. */

  printf("mutex_test: Unlocking\n");
  pthread_mutex_unlock(&g_mutex);

  /* Wait a bit to assure that the thread gets a chance to lock the mutex at
   * least once (it may probably loop and retake the mutex several times)
   */

  usleep(500 * 1000);

  /* The re-lock the mutex.  The pthread should now be waiting for the lock
   * or a timeout.
   */

  printf("mutex_test: Re-locking\n");
  status = pthread_mutex_lock(&g_mutex);
  if (status != OK)
    {
      fprintf(stderr, "mutex_test: ERROR Failed to get mutex: %d\n", status);
      ASSERT(false);
      goto errout_with_mutex;
    }

  /* The pthread should timeout in two seconds and then terminate.
   * Synchronize with its exit via pthread_join() instead of a wall-clock
   * sleep: the pthread runs below the main task (MUTEX_PRIORITY) and, under
   * heavy periodic load, may be starved of CPU long after its timedlock has
   * correctly timed out, so a fixed sleep could still observe the pthread
   * mid-cleanup and falsely assert a timedlock failure.  Joining blocks
   * until the pthread has actually finished, eliminating the race.
   * See VELAPLATFO-95260.
   */

#ifdef SDCC
  pthread_join(thread, &result);
#else
  pthread_join(thread, NULL);
#endif

  /* The pthread should have terminated because of the timeout. */

  if (g_result != ETIMEDOUT)
    {
      fprintf(stderr, "mutex_test: ERROR: Result was not ETIMEDOUT: %d\n",
              g_result);
      ASSERT(false);
    }
  else
    {
      printf("mutex_test: PASSED\n");
    }

errout_with_lock:
  pthread_mutex_unlock(&g_mutex);
errout_with_mutex:
  pthread_mutex_destroy(&g_mutex);

  timedmutex_timeout_regression_test(NULL);
  clocklock_test();
}
