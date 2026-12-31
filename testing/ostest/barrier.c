/****************************************************************************
 * apps/testing/ostest/barrier.c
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
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define HALF_SECOND 500000L

/****************************************************************************
 * Private Data
 ****************************************************************************/

static DEFINE_PER_CPU_BSS_BMP(pthread_barrier_t, barrier);
#define barrier this_cpu_var_bmp(barrier)

#if defined(CONFIG_PIPES) && !defined(CONFIG_DISABLE_ALL_SIGNALS)
static sem_t g_event;
static int g_pipe[2];
#endif

#ifdef CONFIG_CANCELLATION_POINTS
static pthread_barrier_t cancel_barrier;
static volatile int g_cancel_waiting;
static volatile int g_cancel_survived;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: barrier_func
 ****************************************************************************/

static void *barrier_func(void *parameter)
{
  int id  = (int)((intptr_t)parameter);
  int status;

  printf("barrier_func: Thread %d started\n",  id);
  usleep(HALF_SECOND);

  /* Wait at the barrier until all threads are synchronized. */

  printf("barrier_func: Thread %d calling pthread_barrier_wait()\n",
         id);
  FFLUSH();
  status = pthread_barrier_wait(&barrier);
  if (status == 0)
    {
      printf("barrier_func: Thread %d, back with "
             "status=0 (I am not special)\n",
             id);
    }
  else if (status == PTHREAD_BARRIER_SERIAL_THREAD)
    {
      printf("barrier_func: Thread %d, back with "
             "status=PTHREAD_BARRIER_SERIAL_THREAD (I AM SPECIAL)\n",
             id);
    }
  else
    {
      printf("barrier_func: ERROR thread %d could not get semaphore value\n",
             id);
      ASSERT(false);
    }

  FFLUSH();

  usleep(HALF_SECOND);
  printf("barrier_func: Thread %d done\n",  id);
  FFLUSH();
  return NULL;
}

#if defined(CONFIG_PIPES) && !defined(CONFIG_DISABLE_ALL_SIGNALS)
static void barrier_handler(int signo)
{
  int saved = errno;
  char ch;

  sem_post(&g_event);
  ASSERT(read(g_pipe[0], &ch, 1) == 1);
  errno = saved;
}

static FAR void *barrier_waiter(FAR void *arg)
{
  sigset_t set;

  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  ASSERT(pthread_sigmask(SIG_UNBLOCK, &set, NULL) == 0);
  ASSERT(pthread_barrier_wait(&barrier) == 0);
  return NULL;
}

static FAR void *barrier_repeat(FAR void *arg)
{
  int status;

  ASSERT(pthread_barrier_wait(&barrier) == PTHREAD_BARRIER_SERIAL_THREAD);
  sem_post(&g_event);
  status = pthread_barrier_wait(&barrier);
  sem_post(&g_event);
  return (FAR void *)(intptr_t)status;
}

static void barrier_wait_event(void)
{
  struct timespec limit;
  int ret;

  ASSERT(clock_gettime(CLOCK_REALTIME, &limit) == 0);
  limit.tv_sec += 2;
  do
    {
      ret = sem_timedwait(&g_event, &limit);
    }
  while (ret < 0 && errno == EINTR);

  ASSERT(ret == 0);
}

static void barrier_reuse_test(void)
{
  struct sigaction act;
  struct sigaction old;
  pthread_addr_t result;
  pthread_t waiter;
  pthread_t repeat;
  int value;
  int status;
  int i;
  bool early;

  ASSERT(pipe(g_pipe) == 0);
  ASSERT(sem_init(&g_event, 0, 0) == 0);
  memset(&act, 0, sizeof(act));
  act.sa_handler = barrier_handler;
  sigemptyset(&act.sa_mask);
  ASSERT(sigaction(SIGUSR1, &act, &old) == 0);
  ASSERT(pthread_barrier_init(&barrier, NULL, 2) == 0);
  ASSERT(pthread_create(&waiter, NULL, barrier_waiter, NULL) == 0);

  /* Interrupt the first waiter only after it has blocked. */

  for (i = 0; i < 1000; i++)
    {
      ASSERT(sem_getvalue(&barrier.sem, &value) == 0);
      if (value < 0)
        {
          break;
        }

      usleep(1000);
    }

  ASSERT(value < 0);
  ASSERT(pthread_kill(waiter, SIGUSR1) == 0);
  barrier_wait_event();

  /* Keep the waiter in its handler while the peer reuses the barrier. */

  ASSERT(pthread_create(&repeat, NULL, barrier_repeat, NULL) == 0);
  barrier_wait_event();
  usleep(100000);
  early = sem_trywait(&g_event) == 0;
  ASSERT(early || errno == EAGAIN);

  /* Release the handler and supply the missing second participant. */

  ASSERT(write(g_pipe[1], "x", 1) == 1);
  status = pthread_barrier_wait(&barrier);
  ASSERT(pthread_join(waiter, NULL) == 0);
  ASSERT(pthread_join(repeat, &result) == 0);
  ASSERT(sigaction(SIGUSR1, &old, NULL) == 0);
  close(g_pipe[0]);
  close(g_pipe[1]);
  sem_destroy(&g_event);
  ASSERT(pthread_barrier_destroy(&barrier) == 0);

  printf("barrier_reuse_test: %s\n",
         early ? "ERROR round two returned early" : "PASSED");
  FFLUSH();
  ASSERT(!early);
  ASSERT(status == 0 || status == PTHREAD_BARRIER_SERIAL_THREAD);
  ASSERT((intptr_t)result == PTHREAD_BARRIER_SERIAL_THREAD - status);
}
#endif

#ifdef CONFIG_CANCELLATION_POINTS
static void *barrier_cancel_waiter(void *parameter)
{
  int status;

  (void)parameter;
  g_cancel_waiting = 1;

  status = pthread_barrier_wait(&cancel_barrier);
  if (status != 0 && status != PTHREAD_BARRIER_SERIAL_THREAD)
    {
      printf("barrier_cancel_waiter: ERROR status=%d\n", status);
      ASSERT(false);
    }

  g_cancel_survived = 1;
  pthread_testcancel();
  return NULL;
}

static void *barrier_cancel_peer(void *parameter)
{
  int status;

  (void)parameter;
  status = pthread_barrier_wait(&cancel_barrier);
  if (status != 0 && status != PTHREAD_BARRIER_SERIAL_THREAD)
    {
      printf("barrier_cancel_peer: ERROR status=%d\n", status);
      ASSERT(false);
    }

  return NULL;
}

static void barrier_cancel_test(void)
{
  pthread_t waiter;
  pthread_t peer;
  pthread_addr_t result;
  pthread_attr_t attr;
  int status;
  int i;

  printf("barrier_cancel_test: Initializing barrier\n");

  status = pthread_barrier_init(&cancel_barrier, NULL, 3);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR init status=%d\n", status);
      ASSERT(false);
      return;
    }

  status = pthread_attr_init(&attr);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR attr init status=%d\n", status);
      ASSERT(false);
      goto destroy_barrier;
    }

  g_cancel_waiting = 0;
  g_cancel_survived = 0;

  status = pthread_create(&waiter, &attr, barrier_cancel_waiter, NULL);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR waiter create status=%d\n", status);
      ASSERT(false);
      goto destroy_attr;
    }

  for (i = 0; i < 1000 && !g_cancel_waiting; i++)
    {
      usleep(1000);
    }

  if (!g_cancel_waiting)
    {
      printf("barrier_cancel_test: ERROR waiter did not start\n");
      ASSERT(false);
      goto destroy_attr;
    }

  usleep(HALF_SECOND);
  status = pthread_cancel(waiter);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR cancel status=%d\n", status);
      ASSERT(false);
      goto destroy_attr;
    }

  status = pthread_create(&peer, &attr, barrier_cancel_peer, NULL);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR peer create status=%d\n", status);
      ASSERT(false);
      goto destroy_attr;
    }

  status = pthread_barrier_wait(&cancel_barrier);
  if (status != 0 && status != PTHREAD_BARRIER_SERIAL_THREAD)
    {
      printf("barrier_cancel_test: ERROR main wait status=%d\n", status);
      ASSERT(false);
    }

  status = pthread_join(waiter, &result);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR waiter join status=%d\n", status);
      ASSERT(false);
    }

  status = pthread_join(peer, &result);
  if (status != 0)
    {
      printf("barrier_cancel_test: ERROR peer join status=%d\n", status);
      ASSERT(false);
    }

  if (!g_cancel_survived)
    {
      printf("barrier_cancel_test: ERROR waiter canceled before release\n");
      ASSERT(false);
    }
  else
    {
      printf("barrier_cancel_test: PASSED\n");
    }

destroy_attr:
  pthread_attr_destroy(&attr);
destroy_barrier:
  pthread_barrier_destroy(&cancel_barrier);
  FFLUSH();
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: barrier_test
 ****************************************************************************/

void barrier_test(void)
{
  pthread_t barrier_thread[CONFIG_TESTING_OSTEST_NBARRIER_THREADS];
  pthread_addr_t result;
  pthread_attr_t attr;
  pthread_barrierattr_t barrierattr;
  int status;
  int i;

  printf("barrier_test: Initializing barrier\n");

  /* Create the barrier */

  status = pthread_barrierattr_init(&barrierattr);
  if (status != OK)
    {
      printf("barrier_test: pthread_barrierattr_init failed, status=%d\n",
             status);
    }

  status = pthread_barrier_init(&barrier, &barrierattr,
                                CONFIG_TESTING_OSTEST_NBARRIER_THREADS);
  if (status != OK)
    {
      printf("barrier_test: pthread_barrier_init failed, status=%d\n",
             status);
    }

  /* Start CONFIG_TESTING_OSTEST_NBARRIER_THREADS thread instances */

  status = pthread_attr_init(&attr);
  if (status != OK)
    {
      printf("barrier_test: pthread_attr_init failed, status=%d\n",
              status);
    }

  for (i = 0; i < CONFIG_TESTING_OSTEST_NBARRIER_THREADS; i++)
    {
      status = pthread_create(&barrier_thread[i], &attr, barrier_func,
                              (pthread_addr_t)((uintptr_t)i));
      if (status != 0)
        {
          printf("barrier_test: ERROR thread %d create, status=%d\n",
                 i, status);
          printf("barrier_test: Test aborted with waiting threads\n");
          ASSERT(false);
          goto abort_test;
        }
      else
        {
          printf("barrier_test: Thread %d created\n", i);
        }
    }

  FFLUSH();

  /* Wait for all thread instances to complete */

  for (i = 0; i < CONFIG_TESTING_OSTEST_NBARRIER_THREADS; i++)
    {
      status = pthread_join(barrier_thread[i], &result);
      if (status != 0)
        {
          printf("barrier_test: ERROR thread %d join, status=%d\n",
                 i, status);
          ASSERT(false);
        }
      else
        {
          printf("barrier_test: Thread %d completed with result=%p\n",
                 i, result);
        }
    }

  /* Destroy the barrier */

abort_test:
  status = pthread_barrier_destroy(&barrier);
  if (status != OK)
    {
      printf("barrier_test: pthread_barrier_destroy failed, status=%d\n",
             status);
    }

  status = pthread_barrierattr_destroy(&barrierattr);
  if (status != OK)
    {
      printf("barrier_test: pthread_barrierattr_destroy failed, status=%d\n",
             status);
    }

#ifdef CONFIG_CANCELLATION_POINTS
  barrier_cancel_test();
#endif

#if defined(CONFIG_PIPES) && !defined(CONFIG_DISABLE_ALL_SIGNALS)
  barrier_reuse_test();
#endif

  FFLUSH();
}
