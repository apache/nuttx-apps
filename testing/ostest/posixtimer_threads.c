/****************************************************************************
 * apps/testing/ostest/posixtimer_threads.c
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
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/atomic.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define DELETE_ROUNDS   512  /* Timers that two threads delete */
#define DELETE_SPINS    128  /* The longest delay of one of them, in turns */
#define MEET_SPINS      1000 /* Turns of meet() before it yields the CPU */
#define USE_THREADS     3    /* Threads that use the timer of another one */
#define USE_MSEC        300  /* How long they do that */
#define SETTIME_ROUNDS  4    /* Timers set while their function runs */

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* What the threads of one test share */

struct timer_threads_s
{
  volatile timer_t timer;   /* The timer that the threads use */
  volatile bool stop;       /* The threads end */
  volatile int status;      /* Result of the second timer_delete() */
  atomic_t steps[2];        /* meet() */
  atomic_t nthreads;        /* Threads of use_test() that started */
  atomic_t errors;          /* Calls that failed and must not */
#ifdef CONFIG_SIG_EVTHREAD
  sem_t running;            /* The notification function runs */
  sem_t finish;             /* The notification function may end */
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: create_timer
 ****************************************************************************/

static timer_t create_timer(FAR struct sigevent *notify)
{
  timer_t timerid = 0;

  if (timer_create(CLOCK_MONOTONIC, notify, &timerid) != OK)
    {
      printf("timer_threads_test: ERROR timer_create failed, errno=%d\n",
             errno);
      ASSERT(false);
    }

  return timerid;
}

/****************************************************************************
 * Name: start_thread
 ****************************************************************************/

static void start_thread(FAR pthread_t *thread, pthread_startroutine_t entry,
                         FAR struct timer_threads_s *state)
{
  int status = pthread_create(thread, NULL, entry, state);

  if (status != 0)
    {
      printf("timer_threads_test: ERROR pthread_create failed, status=%d\n",
             status);
      ASSERT(false);
    }
}

/****************************************************************************
 * Name: meet
 *
 * Description:
 *   Two threads wait for each other, and go on at the same time if there
 *   are two CPUs.  sched_yield() would make the one that waits late, so it
 *   comes only after some time: with one CPU the other thread needs it.
 *
 ****************************************************************************/

static void meet(FAR struct timer_threads_s *state, int me)
{
  int step = atomic_read(&state->steps[me]) + 1;
  int spins = 0;

  atomic_set_release(&state->steps[me], step);
  while (atomic_read_acquire(&state->steps[1 - me]) < step)
    {
      if (++spins > MEET_SPINS)
        {
          sched_yield();
        }
    }
}

/****************************************************************************
 * Name: delete_thread
 ****************************************************************************/

static FAR void *delete_thread(FAR void *arg)
{
  FAR struct timer_threads_s *state = arg;
  int i;

  for (i = 0; i < DELETE_ROUNDS; i++)
    {
      meet(state, 1);
      state->status = timer_delete(state->timer) == OK ? OK : errno;
      meet(state, 1);
    }

  return NULL;
}

/****************************************************************************
 * Name: delete_test
 *
 * Description:
 *   Two threads delete the same timer at the same time: one call returns 0,
 *   and the other one fails with EINVAL.
 *
 ****************************************************************************/

static void delete_test(void)
{
  struct timer_threads_s state;
  struct sigevent notify;
  pthread_t thread;
  volatile int spins;
  int status;
  int i;

  memset(&notify, 0, sizeof(notify));
  notify.sigev_notify = SIGEV_NONE;

  memset(&state, 0, sizeof(state));
  start_thread(&thread, delete_thread, &state);

  for (i = 0; i < DELETE_ROUNDS; i++)
    {
      state.timer = create_timer(&notify);
      meet(&state, 0);

      /* The last thread to arrive does not wait, so it is always a little
       * earlier.  Try other delays, to have both calls at the same time.
       */

      for (spins = i % DELETE_SPINS; spins > 0; spins--)
        {
        }

      status = timer_delete(state.timer) == OK ? OK : errno;
      meet(&state, 0);

      if (!(status == OK && state.status == EINVAL) &&
          !(status == EINVAL && state.status == OK))
        {
          printf("timer_threads_test: ERROR round %d: two timer_delete() "
                 "of one timer give %d and %d\n", i, status, state.status);
          ASSERT(false);
        }
    }

  pthread_join(thread, NULL);
  printf("timer_threads_test: two threads deleted %d timers\n",
         DELETE_ROUNDS);
}

/****************************************************************************
 * Name: use_thread
 *
 * Description:
 *   Set, read and delete the timer of another thread.  A call fails with
 *   EINVAL if the timer is deleted.
 *
 ****************************************************************************/

static FAR void *use_thread(FAR void *arg)
{
  FAR struct timer_threads_s *state = arg;
  struct itimerspec value;
  struct itimerspec ovalue;
  timer_t timerid;
  int ret;
  int n;

  memset(&value, 0, sizeof(value));
  value.it_value.tv_nsec = 1;

  /* Each thread starts with another call */

  n = atomic_add(&state->nthreads, 1);
  while (!state->stop)
    {
      timerid = state->timer;
      switch (n++ % 7)
        {
          case 0:
          case 2:
          case 4:

            /* The shortest time, with and without a period */

            value.it_interval.tv_nsec = 1 - value.it_interval.tv_nsec;
            ret = timer_settime(timerid, 0, &value, &ovalue);
            break;

          case 1:
          case 5:
            ret = timer_gettime(timerid, &ovalue);
            break;

          case 3:
            ret = timer_getoverrun(timerid);
            break;

          default:
            ret = timer_delete(timerid);
            break;
        }

      if (ret < 0 && errno != EINVAL)
        {
          atomic_add(&state->errors, 1);
        }

      sched_yield();
    }

  return NULL;
}

/****************************************************************************
 * Name: use_test
 *
 * Description:
 *   Make and delete timers while other threads set, read and delete them.
 *
 ****************************************************************************/

static void use_test(void)
{
  struct timer_threads_s state;
  struct sigevent notify;
  struct timespec start;
  struct timespec now;
  pthread_t threads[USE_THREADS];
  timer_t timerid;
  int count = 0;
  int msec;
  int i;

  memset(&notify, 0, sizeof(notify));
  notify.sigev_notify = SIGEV_NONE;

  memset(&state, 0, sizeof(state));
  for (i = 0; i < USE_THREADS; i++)
    {
      start_thread(&threads[i], use_thread, &state);
    }

  clock_gettime(CLOCK_MONOTONIC, &start);

  do
    {
      timerid = create_timer(&notify);
      state.timer = timerid;
      for (i = count++ % 16; i >= 0; i--)
        {
          sched_yield();
        }

      /* Another thread can be first */

      if (timer_delete(timerid) != OK && errno != EINVAL)
        {
          atomic_add(&state.errors, 1);
        }

      clock_gettime(CLOCK_MONOTONIC, &now);
      msec = (now.tv_sec - start.tv_sec) * 1000 +
             (now.tv_nsec - start.tv_nsec) / 1000000;
    }
  while (msec < USE_MSEC);

  state.stop = true;
  for (i = 0; i < USE_THREADS; i++)
    {
      pthread_join(threads[i], NULL);
    }

  printf("timer_threads_test: %d threads used %d timers\n",
         USE_THREADS, count);
  if (atomic_read(&state.errors) != 0)
    {
      printf("timer_threads_test: ERROR a call failed, and not with "
             "EINVAL\n");
      ASSERT(false);
    }
}

#ifdef CONFIG_SIG_EVTHREAD
/****************************************************************************
 * Name: wait_sem
 ****************************************************************************/

static void wait_sem(FAR sem_t *sem)
{
  while (sem_wait(sem) < 0)
    {
      ASSERT(errno == EINTR);
    }
}

/****************************************************************************
 * Name: notify_function
 ****************************************************************************/

static void notify_function(union sigval value)
{
  FAR struct timer_threads_s *state = value.sival_ptr;

  sem_post(&state->running);
  wait_sem(&state->finish);
}

/****************************************************************************
 * Name: set_timer
 ****************************************************************************/

static void set_timer(FAR struct timer_threads_s *state, time_t sec,
                      long nsec, time_t interval)
{
  struct itimerspec value;

  memset(&value, 0, sizeof(value));
  value.it_value.tv_sec    = sec;
  value.it_value.tv_nsec   = nsec;
  value.it_interval.tv_sec = interval;

  if (timer_settime(state->timer, 0, &value, NULL) != OK)
    {
      printf("timer_threads_test: ERROR timer_settime failed, errno=%d\n",
             errno);
      ASSERT(false);
    }
}

/****************************************************************************
 * Name: arm_thread
 ****************************************************************************/

static FAR void *arm_thread(FAR void *arg)
{
  set_timer(arg, 1000, 0, 500);
  return NULL;
}

/****************************************************************************
 * Name: disarm_thread
 ****************************************************************************/

static FAR void *disarm_thread(FAR void *arg)
{
  set_timer(arg, 0, 0, 0);
  return NULL;
}

/****************************************************************************
 * Name: settime_test
 *
 * Description:
 *   While the notification function of a timer runs, one thread arms the
 *   timer and another one disarms it.  Both wait for the function.  Then the
 *   timer has the values of one call, not of both.
 *
 ****************************************************************************/

static void settime_test(void)
{
  struct timer_threads_s state;
  struct sigevent notify;
  struct itimerspec value;
  pthread_t threads[2];
  bool periodic;
  bool armed;
  int i;

  memset(&state, 0, sizeof(state));
  sem_init(&state.running, 0, 0);
  sem_init(&state.finish, 0, 0);

  memset(&notify, 0, sizeof(notify));
  notify.sigev_notify          = SIGEV_THREAD;
  notify.sigev_notify_function = notify_function;
  notify.sigev_value.sival_ptr = &state;
  state.timer = create_timer(&notify);

  for (i = 0; i < SETTIME_ROUNDS; i++)
    {
      set_timer(&state, 0, 1, 0);
      wait_sem(&state.running);

      /* The test needs no exact time: a thread that comes after the end of
       * the function is only an easier case.
       */

      start_thread(&threads[0], i % 2 ? disarm_thread : arm_thread, &state);
      usleep(10000);
      start_thread(&threads[1], i % 2 ? arm_thread : disarm_thread, &state);
      usleep(10000);
      sem_post(&state.finish);

      pthread_join(threads[0], NULL);
      pthread_join(threads[1], NULL);

      if (timer_gettime(state.timer, &value) != OK)
        {
          printf("timer_threads_test: ERROR timer_gettime failed, "
                 "errno=%d\n", errno);
          ASSERT(false);
        }

      armed    = value.it_value.tv_sec != 0 || value.it_value.tv_nsec != 0;
      periodic = value.it_interval.tv_sec != 0;
      if (armed != periodic)
        {
          printf("timer_threads_test: ERROR round %d: the timer has the "
                 "values of two calls, armed=%d periodic=%d\n",
                 i, armed, periodic);
          ASSERT(false);
        }
    }

  if (timer_delete(state.timer) != OK)
    {
      printf("timer_threads_test: ERROR timer_delete failed, errno=%d\n",
             errno);
      ASSERT(false);
    }

  sem_destroy(&state.running);
  sem_destroy(&state.finish);
  printf("timer_threads_test: two threads set a timer %d times while its "
         "function ran\n", SETTIME_ROUNDS);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: timer_threads_test
 *
 * Description:
 *   Several threads use one POSIX timer at the same time.
 *
 ****************************************************************************/

void timer_threads_test(void)
{
  printf("timer_threads_test: Started\n");
#ifdef CONFIG_SIG_EVTHREAD
  settime_test();
  FFLUSH();
#endif
  delete_test();
  FFLUSH();
  use_test();
  printf("timer_threads_test: Done\n");
  FFLUSH();
}
