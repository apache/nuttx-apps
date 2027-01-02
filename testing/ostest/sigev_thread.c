/****************************************************************************
 * apps/testing/ostest/sigev_thread.c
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
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Private Definitions
 ****************************************************************************/

#define MY_TIMER_SIGNAL SIGRTMIN
#define SIGVALUE_INT    42

#if !defined(CONFIG_DISABLE_PTHREAD) && !defined(CONFIG_FDPIC) && \
    !defined(CONFIG_BUILD_KERNEL)
#  define TEST_SIGEV_CONTEXT 1

struct sigev_context_s
{
  sem_t entered;
  sem_t release;
  sem_t done;
  timer_t timer;
  pid_t pid;
#ifdef CONFIG_DEV_NULL
  int fd;
#endif
};
#endif

/****************************************************************************
 * Private Data
 ****************************************************************************/

static DEFINE_PER_CPU_BSS_BMP(sem_t, g_sigev_thread_sem);
#define g_sigev_thread_sem this_cpu_var_bmp(g_sigev_thread_sem)
static DEFINE_PER_CPU_BSS_BMP(int, g_value_received);
#define g_value_received this_cpu_var_bmp(g_value_received)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void sigev_thread_callback(union sigval value)
{
  int sival_int = value.sival_int;

  printf("sigev_thread_callback: Received value %d\n" , sival_int);

  g_value_received = sival_int;
  sem_post(&g_sigev_thread_sem);
}

#ifdef TEST_SIGEV_CONTEXT
static void sigev_wait(FAR sem_t *sem)
{
  struct timespec limit;
  int ret;

  ASSERT(clock_gettime(CLOCK_MONOTONIC, &limit) == 0);
  limit.tv_sec += 5;
  do
    {
      ret = sem_clockwait(sem, CLOCK_MONOTONIC, &limit);
    }
  while (ret < 0 && errno == EINTR);

  ASSERT(ret == 0);
}

static void sigev_first(union sigval value)
{
  FAR struct sigev_context_s *ctx = value.sival_ptr;

  ASSERT(getpid() == ctx->pid);
#ifdef CONFIG_DEV_NULL
  ASSERT(fcntl(ctx->fd, F_GETFD) >= 0);
#endif

  ASSERT(sem_post(&ctx->entered) == 0);
  sigev_wait(&ctx->release);
  ASSERT(sem_post(&ctx->done) == 0);
}

static void sigev_second(union sigval value)
{
  FAR struct sigev_context_s *ctx = value.sival_ptr;

  ASSERT(getpid() == ctx->pid);
  ASSERT(sem_post(&ctx->release) == 0);
  ASSERT(sem_post(&ctx->done) == 0);
}

static FAR void *sigev_register(FAR void *arg)
{
  FAR struct sigev_context_s *ctx = arg;
  struct sigevent event;

  memset(&event, 0, sizeof(event));
  event.sigev_notify = SIGEV_THREAD;
  event.sigev_value.sival_ptr = ctx;
  event.sigev_notify_function = sigev_first;
  ASSERT(timer_create(CLOCK_MONOTONIC, &event, &ctx->timer) == 0);
  return NULL;
}

static void sigev_context_test(void)
{
  struct sigev_context_s ctx;
  struct sigevent event;
  struct itimerspec delay;
  pthread_t thread;
  timer_t second;

  ctx.pid = getpid();
#ifdef CONFIG_DEV_NULL
  ctx.fd = open("/dev/null", O_RDONLY);
  ASSERT(ctx.fd >= 0);
#endif

  ASSERT(sem_init(&ctx.entered, 0, 0) == 0);
  ASSERT(sem_init(&ctx.release, 0, 0) == 0);
  ASSERT(sem_init(&ctx.done, 0, 0) == 0);

  /* Arm the timer only after its registering thread has exited. */

  ASSERT(pthread_create(&thread, NULL, sigev_register, &ctx) == 0);
  ASSERT(pthread_join(thread, NULL) == 0);
  memset(&delay, 0, sizeof(delay));
  delay.it_value.tv_nsec = 10000000;
  ASSERT(timer_settime(ctx.timer, 0, &delay, NULL) == 0);
  sigev_wait(&ctx.entered);

  /* The second callback must run while the first is blocked. */

  memset(&event, 0, sizeof(event));
  event.sigev_notify = SIGEV_THREAD;
  event.sigev_value.sival_ptr = &ctx;
  event.sigev_notify_function = sigev_second;
  ASSERT(timer_create(CLOCK_MONOTONIC, &event, &second) == 0);
  ASSERT(timer_settime(second, 0, &delay, NULL) == 0);
  sigev_wait(&ctx.done);
  sigev_wait(&ctx.done);

  ASSERT(timer_delete(second) == 0);
  ASSERT(timer_delete(ctx.timer) == 0);
  sem_destroy(&ctx.done);
  sem_destroy(&ctx.release);
  sem_destroy(&ctx.entered);
#ifdef CONFIG_DEV_NULL
  close(ctx.fd);
#endif

  printf("sigev_thread_test: Callback context and overlap passed\n");
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void sigev_thread_test(void)
{
  struct sigevent notify;
  struct itimerspec timer;
  timer_t timerid;
  int status;

  printf("sigev_thread_test: Initializing semaphore to 0\n");
  sem_init(&g_sigev_thread_sem, 0, 0);
  g_value_received = -1;

  /* Create the POSIX timer */

  printf("sigev_thread_test: Creating timer\n");

  notify.sigev_notify            = SIGEV_THREAD;
  notify.sigev_signo             = MY_TIMER_SIGNAL;
  notify.sigev_value.sival_int   = SIGVALUE_INT;
  notify.sigev_notify_function   = sigev_thread_callback;
  notify.sigev_notify_attributes = NULL;

  status = timer_create(CLOCK_REALTIME, &notify, &timerid);
  if (status != OK)
    {
      printf("sigev_thread_test: "
             "ERROR timer_create failed, errno=%d\n", errno);
      ASSERT(false);
      goto errorout;
    }

  /* Start the POSIX timer */

  printf("sigev_thread_test: Starting timer\n");

  timer.it_value.tv_sec     = 2;
  timer.it_value.tv_nsec    = 0;
  timer.it_interval.tv_sec  = 2;
  timer.it_interval.tv_nsec = 0;

  status = timer_settime(timerid, 0, &timer, NULL);
  if (status != OK)
    {
      printf("sigev_thread_test: "
             "ERROR timer_settime failed, errno=%d\n", errno);
      ASSERT(false);
      goto errorout;
    }

  /* Take the semaphore */

  printf("sigev_thread_test: Waiting on semaphore\n");

  do
    {
      status = sem_wait(&g_sigev_thread_sem);
      if (status < 0)
        {
          int error = errno;

          if (error == EINTR)

            {
              printf("sigev_thread_test: sem_wait() interrupted by "
                     "signal\n");
            }
          else
            {
              printf("sigev_thread_test: ERROR sem_wait failed, errno=%d\n",
                     error);
              ASSERT(false);
              goto errorout;
            }
        }
    }
  while (status < 0);

  printf("sigev_thread_test: Awakened with no error!\n");

  /* Check sigval */

  printf("sigev_thread_test: g_value_received=%d\n", g_value_received);
  if (g_value_received != SIGVALUE_INT)
    {
      printf("sigev_thread_callback: ERROR sival_int=%d expected %d\n",
             g_value_received, SIGVALUE_INT);
      ASSERT(false);
    }

errorout:
  sem_destroy(&g_sigev_thread_sem);

  /* Then delete the timer */

  printf("sigev_thread_test: Deleting timer\n");
  status = timer_delete(timerid);
  if (status != OK)
    {
      printf("sigev_thread_test: "
             "ERROR timer_create failed, errno=%d\n", errno);
      ASSERT(false);
    }

#ifdef TEST_SIGEV_CONTEXT
  sigev_context_test();
#endif

  printf("sigev_thread_test: Done\n");
}
