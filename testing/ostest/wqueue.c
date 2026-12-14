/****************************************************************************
 * apps/testing/ostest/wqueue.c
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
#include <fcntl.h>
#ifndef CONFIG_DISABLE_PTHREAD
#include <pthread.h>
#endif
#include <sched.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/clock.h>
#include <nuttx/irq.h>
#include <nuttx/wqueue.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define wqtest_assert(f, msg) __ASSERT__(f, __FILE__, __LINE__, msg)

#define SLEEP_TIME              (100 * 1000)
#define TEST_COUNT              100
#define VERIFY_COUNT            100
#define WQUEUE_TEST_TIMEOUT_SEC 2

#define MULTI_QUEUE_COUNT       4
#define MULTI_QUEUE_LOOPS       4
#define MULTI_WORK_PER_QUEUE    8
#define CUSTOM_PRIORITY         100
#define RECURSIVE_DEPTH         3
#define RECURSIVE_CHILDREN      3

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_HRTIMER)
#  define CSECTION_LOOPS        2000
#  ifdef CONFIG_SMP
#    define CSECTION_THREADS    (2 * CPU_SETSIZE)
#  else
#    define CSECTION_THREADS    2
#  endif
#endif

#define WORK_NOTIFIER_TEST_TIMEOUT_US 100000
#define FD1                           10
#define FD2                           11

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_work1_s
{
  bool completed;
};

struct test_work2_s
{
  bool completed;
  bool first_notify;
};

struct test_state_s
{
  struct test_work1_s test_work1;
  struct test_work2_s test_work2;
};

/****************************************************************************
 * Private Functions Prototypes
 ****************************************************************************/

/****************************************************************************
 * Private Data
 ****************************************************************************/

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct sync_cancel_s
{
  sem_t started;
  sem_t finished;
};

struct replace_s
{
  sem_t done;
  int total;
};

struct replace_arg_s
{
  FAR struct replace_s *test;
  int value;
};

#ifdef CONFIG_LIBC_USRWORK

struct usrwork_periodic_s
{
  struct work_s work;
  sem_t done;
  int calls;
  int result;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_usrwork_errors;

#endif /* CONFIG_LIBC_USRWORK */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int wait_sem(FAR sem_t *sem)
{
  struct timespec abstime;
  int ret;

  ret = clock_gettime(CLOCK_REALTIME, &abstime);
  if (ret < 0)
    {
      return -errno;
    }

  abstime.tv_sec += WQUEUE_TEST_TIMEOUT_SEC;

  do
    {
      ret = sem_timedwait(sem, &abstime);
    }
  while (ret < 0 && errno == EINTR);

  return ret < 0 ? -errno : OK;
}

static void empty_worker(FAR void *arg)
{
  UNUSED(arg);
}

static void count_worker(FAR void *arg)
{
  FAR sem_t *sem = arg;

  sem_post(sem);
}

static void replace_worker(FAR void *arg)
{
  FAR struct replace_arg_s *replace = arg;

  replace->test->total += replace->value;
  sem_post(&replace->test->done);
}

static void sync_worker(FAR void *arg)
{
  FAR struct sync_cancel_s *test = arg;

  sem_post(&test->started);
  usleep(SLEEP_TIME);
  sem_post(&test->finished);
}

#ifdef CONFIG_LIBC_USRWORK

static void usrwork_check_result(FAR const char *name, int actual,
                                 int expected)
{
  if (actual != expected)
    {
      printf("wqueue_test: ERROR %s: got %d, expected %d\n",
             name, actual, expected);
      g_usrwork_errors++;
    }
}

static void usrwork_check_true(FAR const char *name, bool result)
{
  if (!result)
    {
      printf("wqueue_test: ERROR %s\n", name);
      g_usrwork_errors++;
    }
}

static void usrwork_periodic_worker(FAR void *arg)
{
  FAR struct usrwork_periodic_s *test = arg;

  test->calls++;
  if (test->calls < 3)
    {
      test->result = work_queue_next(USRWORK, &test->work,
                                     usrwork_periodic_worker, test, 1);
      if (test->result < 0)
        {
          sem_post(&test->done);
        }
    }
  else
    {
      sem_post(&test->done);
    }
}

static void usrwork_api_validation_test(void)
{
  struct work_s work;
  clock_t excessive_delay = WDOG_MAX_DELAY + 1;

  printf("wqueue_test: API validation\n");
  memset(&work, 0, sizeof(work));

  usrwork_check_result("null work",
               work_queue(USRWORK, NULL, empty_worker, NULL, 0), -EINVAL);
  usrwork_check_result("null worker",
               work_queue(USRWORK, &work, NULL, NULL, 0), -EINVAL);
  usrwork_check_result("negative delay",
               work_queue(USRWORK, &work, empty_worker, NULL, -1), -EINVAL);
  usrwork_check_result("excessive delay",
               work_queue(USRWORK, &work, empty_worker, NULL,
                          excessive_delay), -EINVAL);
  usrwork_check_result("negative periodic delay",
               work_queue_next(USRWORK, &work, empty_worker, NULL, -1),
               -EINVAL);
  usrwork_check_result("excessive periodic delay",
               work_queue_next(USRWORK, &work, empty_worker, NULL,
                               excessive_delay), -EINVAL);
  usrwork_check_result("invalid queue",
               work_queue(-1, &work, empty_worker, NULL, 0), -EINVAL);
  usrwork_check_result("invalid periodic queue",
               work_queue_next(-1, &work, empty_worker, NULL, 0), -EINVAL);
  usrwork_check_result("invalid cancel", work_cancel(-1, &work), -EINVAL);
  usrwork_check_result("invalid sync cancel",
                       work_cancel_sync(-1, &work), -EINVAL);
  usrwork_check_result("null cancel", work_cancel(USRWORK, NULL), -EINVAL);
  usrwork_check_result("null sync cancel",
                       work_cancel_sync(USRWORK, NULL), -EINVAL);
  usrwork_check_result("idle cancel", work_cancel(USRWORK, &work), OK);
  usrwork_check_result("idle sync cancel",
                       work_cancel_sync(USRWORK, &work), OK);
  usrwork_check_true("idle work available", work_available(&work));
  printf("wqueue_test: API validation done\n");
}

static void usrwork_priority_test(void)
{
  int priority;

  priority = work_queue_priority(USRWORK);
  printf("wqueue_test: priority = %d, expect = %d\n",
         priority, CONFIG_LIBC_USRWORKPRIORITY);
  usrwork_check_result("USRWORK priority", priority,
                       CONFIG_LIBC_USRWORKPRIORITY);
}

static void usrwork_queue_test(clock_t delay)
{
  struct work_s work;
  sem_t called;
  int ret;

  memset(&work, 0, sizeof(work));
  ret = sem_init(&called, 0, 0);
  usrwork_check_result(
    delay == 0 ? "immediate sem init" : "delayed sem init", ret, OK);
  if (ret < 0)
    {
      return;
    }

  ret = work_queue(USRWORK, &work, count_worker, &called, delay);
  usrwork_check_result(
    delay == 0 ? "immediate queue" : "delayed queue", ret, OK);
  if (ret == OK)
    {
      ret = wait_sem(&called);
      usrwork_check_result(
        delay == 0 ? "immediate callback" : "delayed callback", ret, OK);
    }

  usrwork_check_result("queue cleanup",
                       work_cancel_sync(USRWORK, &work), OK);
  usrwork_check_true("queued work available", work_available(&work));
  usrwork_check_result("queue sem destroy", sem_destroy(&called), OK);
}

static void usrwork_pending_replace_test(void)
{
  struct replace_arg_s first;
  struct replace_arg_s second;
  struct replace_s test;
  struct work_s work;
  int ret;

  printf("wqueue_test: pending replacement\n");
  memset(&test, 0, sizeof(test));
  memset(&work, 0, sizeof(work));
  first.test = &test;
  first.value = 1;
  second.test = &test;
  second.value = 2;

  ret = sem_init(&test.done, 0, 0);
  usrwork_check_result("replacement sem init", ret, OK);
  if (ret < 0)
    {
      return;
    }

  ret = work_queue(USRWORK, &work, replace_worker, &first,
                   MSEC2TICK(100));
  usrwork_check_result("replacement first queue", ret, OK);
  if (ret == OK)
    {
      ret = work_queue(USRWORK, &work, replace_worker, &second, 1);
      usrwork_check_result("replacement second queue", ret, OK);
      if (ret == OK)
        {
          usrwork_check_result("replacement callback",
                               wait_sem(&test.done), OK);
        }
    }

  usrwork_check_result("replacement cleanup",
                       work_cancel_sync(USRWORK, &work), OK);
  usrwork_check_result("replacement total", test.total, 2);
  usrwork_check_true("replacement work available", work_available(&work));
  usrwork_check_result("replacement sem destroy",
                       sem_destroy(&test.done), OK);
}

static void usrwork_pending_cancel_test(void)
{
  struct work_s work;
  sem_t called;
  int count = -1;
  int ret;

  printf("wqueue_test: pending cancel\n");
  memset(&work, 0, sizeof(work));
  ret = sem_init(&called, 0, 0);
  usrwork_check_result("pending sem init", ret, OK);
  if (ret < 0)
    {
      return;
    }

  ret = work_queue(USRWORK, &work, count_worker, &called,
                   MSEC2TICK(100));
  usrwork_check_result("pending queue", ret, OK);
  if (ret == OK)
    {
      usrwork_check_result("pending cancel",
                           work_cancel(USRWORK, &work), OK);
      usleep(150 * 1000);
      usrwork_check_result("pending sem value",
                           sem_getvalue(&called, &count), OK);
      usrwork_check_result("pending callback count", count, 0);
    }

  usrwork_check_result("pending cleanup",
                       work_cancel_sync(USRWORK, &work), OK);
  usrwork_check_true("pending work available", work_available(&work));
  usrwork_check_result("pending sem destroy", sem_destroy(&called), OK);
}

static void usrwork_sync_cancel_test(void)
{
  struct sync_cancel_s test;
  struct work_s work;
  int count = -1;
  int ret;

  printf("wqueue_test: synchronous cancel\n");
  memset(&work, 0, sizeof(work));
  ret = sem_init(&test.started, 0, 0);
  usrwork_check_result("sync started sem init", ret, OK);
  if (ret < 0)
    {
      return;
    }

  ret = sem_init(&test.finished, 0, 0);
  usrwork_check_result("sync finished sem init", ret, OK);
  if (ret < 0)
    {
      sem_destroy(&test.started);
      return;
    }

  ret = work_queue(USRWORK, &work, sync_worker, &test, 0);
  usrwork_check_result("sync queue", ret, OK);
  if (ret == OK)
    {
      ret = wait_sem(&test.started);
      usrwork_check_result("sync callback start", ret, OK);
      if (ret == OK)
        {
          usrwork_check_result("sync cancel",
                               work_cancel_sync(USRWORK, &work), OK);
          usrwork_check_result("sync finished value",
                               sem_getvalue(&test.finished, &count), OK);
          usrwork_check_result("sync finished count", count, 1);
        }
    }

  usrwork_check_result("sync cleanup",
                       work_cancel_sync(USRWORK, &work), OK);
  usrwork_check_true("sync work available", work_available(&work));
  usrwork_check_result("sync finished sem destroy",
                       sem_destroy(&test.finished), OK);
  usrwork_check_result("sync started sem destroy",
                       sem_destroy(&test.started), OK);
}

static void usrwork_periodic_test(void)
{
  struct usrwork_periodic_s test;
  int ret;

  printf("wqueue_test: periodic requeue\n");
  memset(&test, 0, sizeof(test));
  ret = sem_init(&test.done, 0, 0);
  usrwork_check_result("periodic sem init", ret, OK);
  if (ret < 0)
    {
      return;
    }

  test.result = work_queue(USRWORK, &test.work, usrwork_periodic_worker,
                           &test, 1);
  usrwork_check_result("periodic queue", test.result, OK);
  if (test.result == OK)
    {
      usrwork_check_result("periodic callback", wait_sem(&test.done), OK);
    }

  usrwork_check_result("periodic cleanup",
                       work_cancel_sync(USRWORK, &test.work), OK);
  usrwork_check_result("periodic result", test.result, OK);
  usrwork_check_result("periodic calls", test.calls, 3);
  usrwork_check_true("periodic work available", work_available(&test.work));
  usrwork_check_result("periodic sem destroy",
                       sem_destroy(&test.done), OK);
}

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void usrwork_test(void)
{
  g_usrwork_errors = 0;

  printf("wqueue_test: backend = predefined USRWORK\n");
  usrwork_api_validation_test();
  usrwork_priority_test();
  usrwork_queue_test(0);
  usrwork_queue_test(MSEC2TICK(20));
  usrwork_pending_replace_test();
  usrwork_pending_cancel_test();
  usrwork_sync_cancel_test();
  usrwork_periodic_test();

  if (g_usrwork_errors == 0)
    {
      printf("wqueue_test: PASS\n");
    }
  else
    {
      printf("wqueue_test: FAIL (%d errors)\n", g_usrwork_errors);
    }

  ASSERT(g_usrwork_errors == 0);
}

#endif /* CONFIG_LIBC_USRWORK */

#ifndef CONFIG_DISABLE_PTHREAD

/****************************************************************************
 * Private Types
 ****************************************************************************/

typedef FAR void *(*test_thread_entry_t)(FAR void *arg);

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void run_test_thread(test_thread_entry_t entry, FAR void *arg,
                            int priority, int stacksize)
{
  pthread_t thread;
  pthread_attr_t attr;
  struct sched_param sparam;
  int status;

  status = pthread_attr_init(&attr);
  ASSERT(status == OK);

  status = pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
  ASSERT(status == OK);

  memset(&sparam, 0, sizeof(sparam));
  sparam.sched_priority = priority;
  status = pthread_attr_setschedparam(&attr, &sparam);
  ASSERT(status == OK);

  status = pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  ASSERT(status == OK);

  if (stacksize > 0)
    {
      status = pthread_attr_setstacksize(&attr, stacksize);
      ASSERT(status == OK);
    }

  status = pthread_create(&thread, &attr, entry, arg);
  ASSERT(status == OK);
  status = pthread_join(thread, NULL);
  ASSERT(status == OK);
  status = pthread_attr_destroy(&attr);
  ASSERT(status == OK);
}

static void sleep_worker(FAR void *arg)
{
  FAR sem_t *sem = arg;

  usleep(SLEEP_TIME);
  sem_post(sem);
}

struct requeue_s
{
  FAR struct kwork_wqueue_s *wqueue;
  FAR struct work_s *work;
  sem_t started;
  int next_result;
  int queue_result;
};

struct self_free_s
{
  FAR struct kwork_wqueue_s *wqueue;
  sem_t done;
  int result;
};

struct periodic_s
{
  FAR struct kwork_wqueue_s *wqueue;
  struct work_s work;
  sem_t done;
  int calls;
  int result;
};

struct parallel_cancel_s;

struct parallel_worker_s
{
  FAR struct parallel_cancel_s *test;
  sem_t started;
  sem_t release;
  bool short_delay;
};

struct parallel_cancel_s
{
  struct parallel_worker_s worker[2];
  sem_t finished;
};

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_HRTIMER)
struct csection_s
{
  FAR struct kwork_wqueue_s *wqueue;
  struct work_s delayed;
  struct work_s immediate;
  bool incsection;
};
#endif

static void requeue_worker(FAR void *arg)
{
  FAR struct requeue_s *requeue = arg;

  sem_post(&requeue->started);
  usleep(SLEEP_TIME);
  requeue->next_result = work_queue_next_wq(requeue->wqueue,
                                             requeue->work,
                                             empty_worker, NULL, 1);
  requeue->queue_result = work_queue_wq(requeue->wqueue, requeue->work,
                                         empty_worker, NULL, 0);
}

static void self_free_worker(FAR void *arg)
{
  FAR struct self_free_s *self_free = arg;

  self_free->result = work_queue_free(self_free->wqueue);
  sem_post(&self_free->done);
}

static void periodic_worker(FAR void *arg)
{
  FAR struct periodic_s *periodic = arg;

  periodic->calls++;

  if (periodic->calls < 3)
    {
      periodic->result = work_queue_next_wq(periodic->wqueue,
                                             &periodic->work,
                                             periodic_worker,
                                             periodic, 1);

      if (periodic->result < 0)
        {
          sem_post(&periodic->done);
        }
    }
  else
    {
      sem_post(&periodic->done);
    }
}

static void parallel_worker(FAR void *arg)
{
  FAR struct parallel_worker_s *worker = arg;

  sem_post(&worker->started);
  ASSERT(wait_sem(&worker->release) == OK);

  if (worker->short_delay)
    {
      usleep(SLEEP_TIME / 10);
    }
  else
    {
      usleep(SLEEP_TIME);
    }

  sem_post(&worker->test->finished);
}

static FAR void *release_thread(FAR void *arg)
{
  FAR struct parallel_cancel_s *test = arg;

  usleep(SLEEP_TIME / 10);
  sem_post(&test->worker[0].release);
  sem_post(&test->worker[1].release);
  return NULL;
}

static void sync_cancel_test(FAR void *wq)
{
  struct sync_cancel_s sync;
  struct work_s work;
  int count;
  int ret;

  ASSERT(sem_init(&sync.started, 0, 0) == OK);
  ASSERT(sem_init(&sync.finished, 0, 0) == OK);
  memset(&work, 0, sizeof(work));

  ret = work_queue_wq(wq, &work, sync_worker, &sync, 0);
  ASSERT(ret == OK);

  ASSERT(wait_sem(&sync.started) == OK);
  ret = work_cancel_sync_wq(wq, &work);
  ASSERT(ret == OK);

  sem_getvalue(&sync.finished, &count);
  printf("wqueue_test: sync cancel finished = %d, expect = 1\n", count);
  ASSERT(count == 1);

  ASSERT(sem_destroy(&sync.finished) == OK);
  ASSERT(sem_destroy(&sync.started) == OK);
}

static void parallel_cancel_test(FAR void *wq)
{
  struct parallel_cancel_s test;
  struct work_s work;
  pthread_t releaser;
  int count;
  int ret;

  printf("wqueue_test: parallel sync cancel\n");
  memset(&test, 0, sizeof(test));
  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&test.finished, 0, 0) == OK);

  test.worker[0].test = &test;
  test.worker[1].test = &test;
  test.worker[0].short_delay = true;
  ASSERT(sem_init(&test.worker[0].started, 0, 0) == OK);
  ASSERT(sem_init(&test.worker[0].release, 0, 0) == OK);
  ASSERT(sem_init(&test.worker[1].started, 0, 0) == OK);
  ASSERT(sem_init(&test.worker[1].release, 0, 0) == OK);

  ret = work_queue_wq(wq, &work, parallel_worker, &test.worker[0], 0);
  ASSERT(ret == OK);
  ASSERT(wait_sem(&test.worker[0].started) == OK);

  ret = work_queue_wq(wq, &work, parallel_worker, &test.worker[1], 0);
  ASSERT(ret == OK);
  ASSERT(wait_sem(&test.worker[1].started) == OK);

  ret = pthread_create(&releaser, NULL, release_thread, &test);
  ASSERT(ret == OK);
  ret = work_cancel_sync_wq(wq, &work);
  ASSERT(ret == OK);
  ASSERT(pthread_join(releaser, NULL) == OK);

  ASSERT(sem_getvalue(&test.finished, &count) == OK);
  printf("wqueue_test: parallel callbacks = %d, expect = 2\n", count);
  ASSERT(count == 2);
  ASSERT(work_available(&work));

  ASSERT(sem_destroy(&test.worker[1].release) == OK);
  ASSERT(sem_destroy(&test.worker[1].started) == OK);
  ASSERT(sem_destroy(&test.worker[0].release) == OK);
  ASSERT(sem_destroy(&test.worker[0].started) == OK);
  ASSERT(sem_destroy(&test.finished) == OK);
}

/* Each work queues RECURSIVE_CHILDREN new works until RECURSIVE_DEPTH */

struct recursive_s
{
  struct work_s work;
  FAR struct kwork_wqueue_s *wqueue;
  FAR sem_t *done;
  int depth;
};

static void recursive_worker(FAR void *arg)
{
  FAR struct recursive_s *node = arg;
  FAR struct recursive_s *child;
  FAR sem_t *done = node->done;
  int i;

  if (node->depth < RECURSIVE_DEPTH)
    {
      for (i = 0; i < RECURSIVE_CHILDREN; i++)
        {
          child = calloc(1, sizeof(*child));
          ASSERT(child != NULL);
          child->wqueue = node->wqueue;
          child->done   = done;
          child->depth  = node->depth + 1;
          ASSERT(work_queue_wq(child->wqueue, &child->work,
                               recursive_worker, child, 0) == OK);
        }
    }

  free(node);
  sem_post(done);
}

static void recursive_test(void)
{
  FAR struct kwork_wqueue_s *wqueue;
  FAR struct recursive_s *root;
  sem_t done;
  int expect = 0;
  int level = 1;
  int i;

  /* 1 + n + n^2 + ... + n^depth works in total */

  for (i = 0; i <= RECURSIVE_DEPTH; i++)
    {
      expect += level;
      level  *= RECURSIVE_CHILDREN;
    }

  printf("wqueue_test: recursive work, expect %d works\n", expect);
  ASSERT(sem_init(&done, 0, 0) == OK);
  wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL, STACKSIZE, 2);
  ASSERT(wqueue != NULL);

  root = calloc(1, sizeof(*root));
  ASSERT(root != NULL);
  root->wqueue = wqueue;
  root->done   = &done;
  ASSERT(work_queue_wq(wqueue, &root->work, recursive_worker, root, 0)
         == OK);

  for (i = 0; i < expect; i++)
    {
      ASSERT(wait_sem(&done) == OK);
    }

  ASSERT(work_queue_free(wqueue) == OK);
  ASSERT(sem_destroy(&done) == OK);
  printf("wqueue_test: recursive work done\n");
}

static void self_free_test(void)
{
  struct self_free_s self_free;
  struct work_s work;
  int ret;

  printf("wqueue_test: self free\n");
  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&self_free.done, 0, 0) == OK);
  self_free.wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL,
                                       STACKSIZE, 1);
  ASSERT(self_free.wqueue != NULL);
  self_free.result = OK;

  ret = work_queue_wq(self_free.wqueue, &work, self_free_worker,
                      &self_free, 0);
  ASSERT(ret == OK);
  ASSERT(wait_sem(&self_free.done) == OK);
  printf("wqueue_test: self free result = %d, expect = %d\n",
         self_free.result, -EDEADLK);
  ASSERT(self_free.result == -EDEADLK);
  ASSERT(work_queue_free(self_free.wqueue) == OK);
  ASSERT(work_available(&work));
  ASSERT(sem_destroy(&self_free.done) == OK);
}

static void api_validation_test(FAR struct kwork_wqueue_s *wqueue)
{
  struct work_s work;
  clock_t excessive_delay = WDOG_MAX_DELAY + 1;

  printf("wqueue_test: API validation\n");
  memset(&work, 0, sizeof(work));

  ASSERT(work_queue_wq(NULL, &work, empty_worker, NULL, 0) == -EINVAL);
  ASSERT(work_queue_wq(wqueue, NULL, empty_worker, NULL, 0) == -EINVAL);
  ASSERT(work_queue_wq(wqueue, &work, NULL, NULL, 0) == -EINVAL);
  ASSERT(work_queue_wq(wqueue, &work, empty_worker, NULL, -1) == -EINVAL);
  ASSERT(work_queue_wq(wqueue, &work, empty_worker, NULL,
                       excessive_delay) == -EINVAL);
  ASSERT(work_queue_next_wq(wqueue, &work, empty_worker, NULL, -1) ==
         -EINVAL);
  ASSERT(work_queue_next_wq(wqueue, &work, empty_worker, NULL,
                            excessive_delay) == -EINVAL);
  ASSERT(work_queue(-1, &work, empty_worker, NULL, 0) == -EINVAL);
  ASSERT(work_queue_next(-1, &work, empty_worker, NULL, 0) == -EINVAL);
  ASSERT(work_cancel(-1, &work) == -EINVAL);
  ASSERT(work_cancel_sync(-1, &work) == -EINVAL);
  ASSERT(work_cancel_wq(NULL, &work) == -EINVAL);
  ASSERT(work_cancel_wq(wqueue, NULL) == -EINVAL);
  ASSERT(work_cancel_sync_wq(NULL, &work) == -EINVAL);
  ASSERT(work_cancel_sync_wq(wqueue, NULL) == -EINVAL);
  ASSERT(work_queue_priority_wq(NULL) == -EINVAL);

  /* Cancelling idle work reports -ENOENT. */

  ASSERT(work_cancel_wq(wqueue, &work) == -ENOENT);
  ASSERT(work_cancel_sync_wq(wqueue, &work) == -ENOENT);
  ASSERT(work_available(&work));
  printf("wqueue_test: API validation done\n");
}

static void periodic_test(FAR struct kwork_wqueue_s *wqueue)
{
  struct periodic_s periodic;

  printf("wqueue_test: periodic requeue\n");
  memset(&periodic, 0, sizeof(periodic));
  periodic.wqueue = wqueue;
  periodic.result = OK;
  ASSERT(sem_init(&periodic.done, 0, 0) == OK);
  ASSERT(work_queue_wq(wqueue, &periodic.work, periodic_worker,
                       &periodic, 1) == OK);
  ASSERT(wait_sem(&periodic.done) == OK);
  ASSERT(periodic.result == OK);
  ASSERT(periodic.calls == 3);
  ASSERT(work_available(&periodic.work));
  ASSERT(sem_destroy(&periodic.done) == OK);
  printf("wqueue_test: periodic calls = %d, expect = 3\n",
         periodic.calls);
}

static void timeleft_test(FAR struct kwork_wqueue_s *wqueue)
{
  struct sync_cancel_s busy;
  struct work_s block;
  struct work_s work;
  clock_t left;

  printf("wqueue_test: time left\n");
  memset(&block, 0, sizeof(block));
  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&busy.started, 0, 0) == OK);
  ASSERT(sem_init(&busy.finished, 0, 0) == OK);

  /* A work that has not expired yet */

  ASSERT(work_queue_wq(wqueue, &work, empty_worker, NULL,
                       MSEC2TICK(500)) == OK);
  left = work_timeleft(&work);
  ASSERT(left > 0 && left <= MSEC2TICK(500) + 1);
  ASSERT(work_cancel_wq(wqueue, &work) == OK);

  /* Keep the only worker busy, so that an expired work cannot run yet */

  ASSERT(work_queue_wq(wqueue, &block, sync_worker, &busy, 0) == OK);
  ASSERT(wait_sem(&busy.started) == OK);
  ASSERT(work_queue_wq(wqueue, &work, empty_worker, NULL, 1) == OK);
  usleep(SLEEP_TIME / 2);
  left = work_timeleft(&work);
  printf("wqueue_test: time left of an expired work = %lld, expect = 0\n",
         (long long)left);
  ASSERT(left == 0);

  ASSERT(wait_sem(&busy.finished) == OK);
  usleep(SLEEP_TIME);
  ASSERT(work_available(&work));
  ASSERT(sem_destroy(&busy.started) == OK);
  ASSERT(sem_destroy(&busy.finished) == OK);
}

static void pending_replace_test(FAR struct kwork_wqueue_s *wqueue)
{
  struct replace_arg_s first;
  struct replace_arg_s second;
  struct replace_s replace;
  struct work_s work;
  int count;

  printf("wqueue_test: pending replacement\n");
  memset(&replace, 0, sizeof(replace));
  memset(&work, 0, sizeof(work));
  first.test = &replace;
  first.value = 1;
  second.test = &replace;
  second.value = 2;
  ASSERT(sem_init(&replace.done, 0, 0) == OK);

  ASSERT(work_queue_wq(wqueue, &work, replace_worker, &first,
                       MSEC2TICK(200)) == OK);
  ASSERT(work_queue_next_wq(wqueue, &work, replace_worker,
                            &second, 1) == OK);
  ASSERT(wait_sem(&replace.done) == OK);
  usleep(300 * 1000);
  ASSERT(sem_getvalue(&replace.done, &count) == OK);
  ASSERT(count == 0);
  ASSERT(replace.total == 2);
  ASSERT(work_available(&work));
  ASSERT(sem_destroy(&replace.done) == OK);
  printf("wqueue_test: replacement total = %d, expect = 2\n",
         replace.total);
}

static FAR void *tester(FAR void *arg)
{
  FAR void **val = arg;
  struct work_s work;
  int i;
  int ret;

  memset(&work, 0, sizeof(work));
  for (i = 0; i < TEST_COUNT; i++)
    {
      if (val[1] != NULL)
        {
          ret = work_queue_wq(val[1], &work, empty_worker, NULL, 0);
          ASSERT(ret == OK);
          ret = work_cancel_wq(val[1], &work);
          ASSERT(ret == OK || ret == -ENOENT);
        }
      else
        {
          ret = work_queue((int)(uintptr_t)val[0], &work,
                           empty_worker, NULL, 0);
          ASSERT(ret == OK);
          ret = work_cancel((int)(uintptr_t)val[0], &work);
          ASSERT(ret == OK || ret == -ENOENT);
        }

      usleep((int)(uintptr_t)val[2]);
    }

  usleep(SLEEP_TIME); /* Wait for workers to run. */
  return NULL;
}

static FAR void *verifier(FAR void *arg)
{
  FAR void **val = arg;
  sem_t sem;
  sem_t call_sem;
  int call_count;
  int extra_count;
  int i;
  int ret;
  struct work_s work[VERIFY_COUNT + 1];

  ASSERT(sem_init(&sem, 0, 0) == OK);
  ASSERT(sem_init(&call_sem, 0, 0) == OK);
  memset(&work, 0, sizeof(work));

  /* Queue sleep worker. */

  if (val[1] != NULL)
    {
      ret = work_queue_wq(val[1], &work[0], sleep_worker, &sem, 0);
    }
  else
    {
      ret = work_queue((int)(uintptr_t)val[0], &work[0],
                       sleep_worker, &sem, 0);
    }

  ASSERT(ret == OK);

  /* Queue count workers when qid is busy. */

  for (i = 1; i <= VERIFY_COUNT; i++)
    {
      if (val[1] != NULL)
        {
          ret = work_queue_wq(val[1], &work[i], count_worker,
                              &call_sem, 0);
        }
      else
        {
          ret = work_queue((int)(uintptr_t)val[0], &work[i],
                           count_worker, &call_sem, 0);
        }

      ASSERT(ret == OK);
    }

  /* Wait for sleep worker to run. */

  ASSERT(wait_sem(&sem) == OK);

  /* Wait for count workers to run. */

  for (call_count = 0; call_count < VERIFY_COUNT; call_count++)
    {
      ASSERT(wait_sem(&call_sem) == OK);
    }

  usleep(SLEEP_TIME);
  ASSERT(sem_getvalue(&call_sem, &extra_count) == OK);
  ASSERT(extra_count == 0);

  printf("wqueue_test: call = %d, expect = %d\n", call_count, VERIFY_COUNT);

  for (i = 0; i <= VERIFY_COUNT; i++)
    {
      ASSERT(work[i].worker == NULL);
    }

  ASSERT(call_count == VERIFY_COUNT);
  ASSERT(sem_destroy(&call_sem) == OK);
  ASSERT(sem_destroy(&sem) == OK);
  return NULL;
}

static void run_once(int qid, FAR void *wq, int interval,
                     int priority_test, int priority_verify)
{
  FAR void *val[3];

  /* Tester: try race conditions. */

  val[0] = (FAR void *)(uintptr_t)qid;
  val[1] = wq;
  val[2] = (FAR void *)(uintptr_t)interval;
  run_test_thread(tester, val, priority_test, CONFIG_PTHREAD_STACK_DEFAULT);

  /* Verifier: make sure queue is still working properly. */

  run_test_thread(verifier, val, priority_verify,
                  VERIFY_COUNT * sizeof(struct work_s) +
                  CONFIG_PTHREAD_STACK_DEFAULT);
}

void wqueue_priority_test(int qid, FAR void *wq, int prio)
{
  int interval;
  int priority_test;
  int priority_verify;

  for (interval = 0; interval <= 1; interval++)
    {
      for (priority_test  = prio - 1;
           priority_test <= prio + 1;
           priority_test++)
        {
          for (priority_verify  = prio - 1;
               priority_verify <= prio + 1;
               priority_verify++)
            {
              run_once(qid, wq, interval, priority_test, priority_verify);
            }
        }
    }
}

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_WQUEUE_NOTIFIER)
static void test_notifier1_callback(FAR void *arg)
{
  FAR struct test_work1_s *test_work = (FAR struct test_work1_s *)arg;

  printf("notifier_callback: triggered.\n");
  fflush(stdout);
  if (test_work)
    {
      test_work->completed = true;
      printf("test_work1 completed.\n");
      printf("start triggering notifier signal 2.\n");
      work_notifier_signal(WORK_NET_DOWN, (FAR void *)(intptr_t)FD2);
    }
}

static void test_notifier2_callback(FAR void *arg)
{
  FAR struct test_work1_s *test_work = (struct test_work1_s *)arg;

  test_work->completed               = true;
  printf("notifier callback2 triggered.\n");
}

static int create_and_add_notifier(FAR void *test_work,
                                   int evtype,
                                   int fd,
                                   worker_t worker)
{
  struct work_notifier_s info;

  memset(&info, 0, sizeof(struct work_notifier_s));
  info.evtype    = evtype;
  info.qid       = HPWORK;
  info.qualifier = (void *)(intptr_t)fd;
  info.arg       = test_work;
  info.worker    = worker;

  int ret = work_notifier_setup(&info);

  wqtest_assert(ret != -ENOMEM, "wqueue_test: work_notifier_setup() failed");

  return ret;
}

static void test_work_notifier_signal(void)
{
  struct test_state_s test_state;
  unsigned int elapsed  = 0;
  unsigned int elapsed2 = 0;
  int notifier_key1;
  int notifier_key2;

  memset(&test_state.test_work1, 0, sizeof(test_state.test_work1));
  memset(&test_state.test_work2, 0, sizeof(test_state.test_work2));

  notifier_key1 = create_and_add_notifier(
      &test_state.test_work1, WORK_NET_DOWN, FD1, test_notifier1_callback);
  wqtest_assert(notifier_key1 != -ENOMEM,
                "wqueue_test: work_notifier_setup() failed");

  notifier_key2 = create_and_add_notifier(
      &test_state.test_work2, WORK_NET_DOWN, FD2, test_notifier2_callback);
  wqtest_assert(notifier_key2 != -ENOMEM,
                "wqueue_test: work_notifier_setup() failed");

  printf("start sending notifier signal 1.\n");
  work_notifier_signal(WORK_NET_DOWN, (void *)(intptr_t)FD1);

  while (!test_state.test_work1.completed
         && elapsed < WORK_NOTIFIER_TEST_TIMEOUT_US)
    {
      usleep(1000);
      elapsed += 1000;
    }

  wqtest_assert(test_state.test_work1.completed, NULL);

  if (test_state.test_work1.completed)
    {
      printf("notifier 1 processed success.\n");
    }
  else
    {
      printf("notifier 1 processing failed.\n");
    }

  while (!test_state.test_work2.completed
         && elapsed2 < WORK_NOTIFIER_TEST_TIMEOUT_US)
    {
      usleep(1000);
      elapsed2 += 1000;
    }

  wqtest_assert(test_state.test_work2.completed, NULL);

  if (test_state.test_work2.completed)
    {
      printf("notifier 2 processed success.\n");
    }
  else
    {
      printf("notifier 2 processing failed.\n");
    }

  work_notifier_teardown(notifier_key1);
  work_notifier_teardown(notifier_key2);
}

static void test_notifier_callback2(FAR void *arg)
{
  FAR struct test_work2_s *test_work = (struct test_work2_s *)arg;

  if (test_work->first_notify)
    {
      printf("notifier callback2 triggered:first notify.\n");
      test_work->first_notify = false;
    }
  else
    {
      printf("notifier callback2 triggered:second notify.\n");
      test_work->completed = true;
    }
}

static void test_work_notifier_teardown(void)
{
  struct test_work2_s test_work;
  int notifier_key;
  int fd                 = 1;
  unsigned int elapsed   = 0;

  test_work.first_notify = true;

  memset(&test_work, 0, sizeof(test_work));

  notifier_key = create_and_add_notifier(&test_work, WORK_NET_DOWN, fd,
                                         test_notifier_callback2);

  printf("start sending notifier signal.\n");
  work_notifier_signal(WORK_NET_DOWN, (FAR void *)(intptr_t)(fd));

  printf("start sending teardown notifier.\n");
  work_notifier_teardown(notifier_key);
  printf("notifier successfully torn down on first attempt.\n");

  test_work.completed = false;
  printf("sending second notifier signal.\n");
  work_notifier_signal(WORK_NET_DOWN, (FAR void *)(intptr_t)fd);

  while (!test_work.completed && elapsed < WORK_NOTIFIER_TEST_TIMEOUT_US)
    {
      usleep(1000);
      elapsed += 1000;
    }

  printf("test completed,work status:%s\n",
         test_work.completed ? "completed" : "teardown");
}
#endif /* CONFIG_BUILD_FLAT && CONFIG_WQUEUE_NOTIFIER */

static void multiple_queue_test(void)
{
  FAR void *wqueue[MULTI_QUEUE_COUNT];
  struct work_s work[MULTI_QUEUE_COUNT][MULTI_WORK_PER_QUEUE];
  char name[MULTI_QUEUE_COUNT][16];
  sem_t finished;
  int loop;
  int q;
  int w;
  int ret;

  printf("wqueue_test: multiple custom queues\n");
  ASSERT(work_queue_create(NULL, CUSTOM_PRIORITY, NULL,
                           STACKSIZE, 1) == NULL);
  ASSERT(work_queue_create("test", CUSTOM_PRIORITY, NULL, 0, 1) == NULL);
  ASSERT(work_queue_create("test", CUSTOM_PRIORITY, NULL,
                           STACKSIZE, 0) == NULL);
  ASSERT(work_queue_free(NULL) < 0);
  ASSERT(sem_init(&finished, 0, 0) == OK);

  for (loop = 0; loop < MULTI_QUEUE_LOOPS; loop++)
    {
      memset(work, 0, sizeof(work));

      for (q = 0; q < MULTI_QUEUE_COUNT; q++)
        {
          snprintf(name[q], sizeof(name[q]), "ostest-wq%d", q);
          wqueue[q] = work_queue_create(name[q], CUSTOM_PRIORITY + q,
                                        NULL, STACKSIZE, q + 1);
          ASSERT(wqueue[q] != NULL);
          ASSERT(work_queue_priority_wq(wqueue[q]) ==
                 CUSTOM_PRIORITY + q);
        }

      for (q = 0; q < MULTI_QUEUE_COUNT; q++)
        {
          for (w = 0; w < MULTI_WORK_PER_QUEUE; w++)
            {
              ret = work_queue_wq(wqueue[q], &work[q][w], count_worker,
                                  &finished, (w & 1) != 0 ? 1 : 0);
              ASSERT(ret == OK);
            }
        }

      for (q = 0; q < MULTI_QUEUE_COUNT * MULTI_WORK_PER_QUEUE; q++)
        {
          ASSERT(wait_sem(&finished) == OK);
        }

      for (q = 0; q < MULTI_QUEUE_COUNT; q++)
        {
          for (w = 0; w < MULTI_WORK_PER_QUEUE; w++)
            {
              ASSERT(work_available(&work[q][w]));
            }
        }

      for (q = MULTI_QUEUE_COUNT - 1; q >= 0; q--)
        {
          ASSERT(work_queue_free(wqueue[q]) == OK);
        }

      printf("wqueue_test: multiple queues loop %d/%d done\n",
             loop + 1, MULTI_QUEUE_LOOPS);
    }

  ASSERT(sem_destroy(&finished) == OK);
  printf("wqueue_test: multiple custom queues done\n");
}

static void teardown_test(void)
{
  FAR void *wqueue;
  struct requeue_s requeue;
  struct sync_cancel_s sync;
  struct work_s work;
  sem_t called;
  int count;
  int ret;

  printf("wqueue_test: teardown\n");

  /* Free a queue while delayed work is still pending. */

  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&called, 0, 0) == OK);
  wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL,
                             STACKSIZE, 1);
  ASSERT(wqueue != NULL);
  ret = work_queue_wq(wqueue, &work, count_worker, &called,
                      MSEC2TICK(500));
  ASSERT(ret == OK);
  ASSERT(work_queue_free(wqueue) == OK);
  ASSERT(work_available(&work));
  usleep(SLEEP_TIME);
  ASSERT(sem_getvalue(&called, &count) == OK);
  printf("wqueue_test: pending callback = %d, expect = 0\n", count);
  ASSERT(count == 0);
  ASSERT(sem_destroy(&called) == OK);

  /* Free a queue while a callback is running. */

  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&sync.started, 0, 0) == OK);
  ASSERT(sem_init(&sync.finished, 0, 0) == OK);
  wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL,
                             STACKSIZE, 1);
  ASSERT(wqueue != NULL);
  ret = work_queue_wq(wqueue, &work, sync_worker, &sync, 0);
  ASSERT(ret == OK);
  ASSERT(wait_sem(&sync.started) == OK);
  ASSERT(work_queue_free(wqueue) == OK);
  ASSERT(work_available(&work));
  ASSERT(sem_getvalue(&sync.finished, &count) == OK);
  printf("wqueue_test: running callback = %d, expect = 1\n", count);
  ASSERT(count == 1);
  ASSERT(sem_destroy(&sync.finished) == OK);
  ASSERT(sem_destroy(&sync.started) == OK);

  /* Reject attempts by a running callback to requeue work after teardown
   * starts.
   */

  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&requeue.started, 0, 0) == OK);
  wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL,
                             STACKSIZE, 1);
  ASSERT(wqueue != NULL);
  requeue.wqueue = wqueue;
  requeue.work = &work;
  requeue.next_result = OK;
  requeue.queue_result = OK;
  ret = work_queue_wq(wqueue, &work, requeue_worker, &requeue, 0);
  ASSERT(ret == OK);
  ASSERT(wait_sem(&requeue.started) == OK);
  ASSERT(work_queue_free(wqueue) == OK);
  ASSERT(requeue.next_result == -ESHUTDOWN);
  ASSERT(requeue.queue_result == -ESHUTDOWN);
  ASSERT(work_available(&work));
  printf("wqueue_test: teardown requeue rejected\n");
  ASSERT(sem_destroy(&requeue.started) == OK);

  printf("wqueue_test: teardown done\n");
}

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_HRTIMER)
static FAR void *csection_thread(FAR void *arg)
{
  FAR struct csection_s *test = arg;
  irqstate_t flags = 0;
  int i;

  for (i = 0; i < CSECTION_LOOPS; i++)
    {
      if (test->incsection)
        {
          flags = enter_critical_section();
        }

      /* A new earliest delayed work starts the queue timer, its cancel
       * stops or moves the timer, and immediate work wakes a worker.
       */

      ASSERT(work_queue_wq(test->wqueue, &test->delayed, empty_worker,
                           NULL, 1 + (i % 3)) == OK);
      ASSERT(work_queue_wq(test->wqueue, &test->immediate, empty_worker,
                           NULL, 0) == OK);
      work_cancel_wq(test->wqueue, &test->delayed);

      if (test->incsection)
        {
          leave_critical_section(flags);
        }
    }

  work_cancel_sync_wq(test->wqueue, &test->delayed);
  work_cancel_sync_wq(test->wqueue, &test->immediate);
  return NULL;
}

static void csection_test(void)
{
  struct csection_s test[CSECTION_THREADS];
  pthread_t thread[CSECTION_THREADS];
  FAR struct kwork_wqueue_s *wqueue;
  int i;

  /* Half of the threads queue and cancel work in the critical section,
   * the other half do the same outside it.  If the two lock orders stop
   * the CPUs, ostest hangs here: no ASSERT reports it.
   */

  printf("wqueue_test: critical section\n");
  wqueue = work_queue_create("test", CUSTOM_PRIORITY, NULL, STACKSIZE, 2);
  ASSERT(wqueue != NULL);

  memset(test, 0, sizeof(test));
  for (i = 0; i < CSECTION_THREADS; i++)
    {
      test[i].wqueue = wqueue;
      test[i].incsection = (i & 1) != 0;
      ASSERT(pthread_create(&thread[i], NULL, csection_thread,
                            &test[i]) == OK);
    }

  for (i = 0; i < CSECTION_THREADS; i++)
    {
      ASSERT(pthread_join(thread[i], NULL) == OK);
      ASSERT(work_available(&test[i].delayed));
      ASSERT(work_available(&test[i].immediate));
    }

  ASSERT(work_queue_free(wqueue) == OK);
  printf("wqueue_test: critical section done\n");
}
#endif

struct run_work_s
{
  sem_t   done;
  int     fd;
  pid_t   pid;
  ssize_t nwritten;
};

struct run_thread_s
{
  FAR struct kwork_wqueue_s *wqueue;
  pthread_t                  thread;
  sem_t                      done;
  useconds_t                 delay;
  int                        ret;
};

static void run_worker(FAR void *arg)
{
  FAR struct run_work_s *rwork = arg;

  rwork->pid = getpid();
  rwork->nwritten = write(rwork->fd, "x", 1);
  sem_post(&rwork->done);
}

static FAR void *run_thread(FAR void *arg)
{
  FAR struct run_thread_s *rthread = arg;

  if (rthread->delay > 0)
    {
      usleep(rthread->delay);
    }

  rthread->ret = work_queue_run(rthread->wqueue);
  sem_post(&rthread->done);
  return NULL;
}

static void run_thread_start(FAR struct run_thread_s *rthread,
                             FAR struct kwork_wqueue_s *wqueue,
                             useconds_t delay)
{
  struct sched_param param;
  pthread_attr_t attr;

  rthread->wqueue = wqueue;
  rthread->delay = delay;
  rthread->ret = -EIO;
  ASSERT(sem_init(&rthread->done, 0, 0) == OK);
  ASSERT(pthread_attr_init(&attr) == OK);
  ASSERT(pthread_attr_setstacksize(&attr, STACKSIZE) == OK);
  ASSERT(pthread_attr_setschedpolicy(&attr, SCHED_FIFO) == OK);
  param.sched_priority = CUSTOM_PRIORITY;
  ASSERT(pthread_attr_setschedparam(&attr, &param) == OK);
  ASSERT(pthread_attr_setinheritsched(&attr,
                                      PTHREAD_EXPLICIT_SCHED) == OK);
  ASSERT(pthread_create(&rthread->thread, &attr, run_thread,
                        rthread) == OK);
  ASSERT(pthread_attr_destroy(&attr) == OK);
}

/* Wait until a work_queue_run() thread returns, and check its result */

static void run_thread_join(FAR struct run_thread_s *rthread, int expect)
{
  ASSERT(wait_sem(&rthread->done) == OK);
  ASSERT(pthread_join(rthread->thread, NULL) == OK);
  printf("wqueue_test: work_queue_run() = %d, expect = %d\n",
         rthread->ret, expect);
  ASSERT(rthread->ret == expect);
  ASSERT(sem_destroy(&rthread->done) == OK);
}

/* Queue run_worker() and check that it ran in this task */

static void run_work_test(FAR struct kwork_wqueue_s *wqueue,
                          FAR struct work_s *work,
                          FAR struct run_work_s *rwork)
{
  ASSERT(work_available(work));
  rwork->pid = -1;
  rwork->nwritten = -1;
  ASSERT(work_queue_wq(wqueue, work, run_worker, rwork, 0) == OK);
  ASSERT(wait_sem(&rwork->done) == OK);
  printf("wqueue_test: worker pid = %d, expect = %d, write = %zd\n",
         (int)rwork->pid, (int)getpid(), rwork->nwritten);
  ASSERT(rwork->pid == getpid());
  ASSERT(rwork->nwritten == 1);
}

/* Threads of this task serve a queue of work_queue_init(): the work runs
 * in this task and uses its file descriptors.
 */

static void run_queue_test(void)
{
  FAR struct kwork_wqueue_s *wqueue;
  struct run_thread_s rthread[3];
  struct self_free_s self_free;
  struct run_work_s rwork;
  struct work_s work;
  int priority;
  int i;

  printf("wqueue_test: work_queue_run\n");
  ASSERT(work_queue_init(0) == NULL);
  ASSERT(work_queue_run(NULL) == -EINVAL);
  ASSERT(work_queue_stop(NULL) == -EINVAL);

  rwork.fd = open("/dev/null", O_WRONLY);
  ASSERT(rwork.fd >= 0);
  ASSERT(sem_init(&rwork.done, 0, 0) == OK);
  memset(&work, 0, sizeof(work));

  /* Work queued before any thread runs the queue */

  wqueue = work_queue_init(2);
  ASSERT(wqueue != NULL);
  ASSERT(work_queue_priority_wq(wqueue) == -ESRCH);

  rwork.pid = -1;
  rwork.nwritten = -1;
  ASSERT(work_queue_wq(wqueue, &work, run_worker, &rwork, 0) == OK);

  for (i = 0; i < 2; i++)
    {
      run_thread_start(&rthread[i], wqueue, 0);
    }

  ASSERT(wait_sem(&rwork.done) == OK);
  printf("wqueue_test: worker pid = %d, expect = %d, write = %zd\n",
         (int)rwork.pid, (int)getpid(), rwork.nwritten);
  ASSERT(rwork.pid == getpid());
  ASSERT(rwork.nwritten == 1);

  /* Both threads serve the queue at the same time */

  sync_cancel_test(wqueue);
  parallel_cancel_test(wqueue);

  /* A third thread gets -EBUSY.  Call it from a thread, so that a
   * regression that lets it serve the queue fails instead of hanging.
   */

  run_thread_start(&rthread[2], wqueue, 0);
  run_thread_join(&rthread[2], -EBUSY);

  /* A worker cannot free its own queue */

  memset(&work, 0, sizeof(work));
  ASSERT(sem_init(&self_free.done, 0, 0) == OK);
  self_free.wqueue = wqueue;
  self_free.result = OK;
  ASSERT(work_queue_wq(wqueue, &work, self_free_worker,
                       &self_free, 0) == OK);
  ASSERT(wait_sem(&self_free.done) == OK);
  printf("wqueue_test: self free result = %d, expect = %d\n",
         self_free.result, -EDEADLK);
  ASSERT(self_free.result == -EDEADLK);
  ASSERT(sem_destroy(&self_free.done) == OK);

  priority = work_queue_priority_wq(wqueue);
  printf("wqueue_test: priority = %d, expect = %d\n",
         priority, CUSTOM_PRIORITY);
  ASSERT(priority == CUSTOM_PRIORITY);
  wqueue_priority_test(0, wqueue, CUSTOM_PRIORITY);

  /* Stop, join the threads, free.  A thread that calls work_queue_run()
   * after work_queue_stop() gets -ESHUTDOWN.
   */

  ASSERT(work_queue_stop(wqueue) == OK);
  ASSERT(work_queue_stop(wqueue) == -EALREADY);
  for (i = 0; i < 2; i++)
    {
      run_thread_join(&rthread[i], OK);
    }

  run_thread_start(&rthread[2], wqueue, 0);
  run_thread_join(&rthread[2], -ESHUTDOWN);
  ASSERT(work_queue_free(wqueue) == OK);

  /* Only one of two threads serves the queue, and the other one calls
   * work_queue_run() after the stop, as when the caller stops the queue
   * because not all its threads could be created.
   */

  wqueue = work_queue_init(2);
  ASSERT(wqueue != NULL);
  run_thread_start(&rthread[0], wqueue, 0);
  memset(&work, 0, sizeof(work));
  run_work_test(wqueue, &work, &rwork);

#ifdef CONFIG_BUILD_FLAT
  ASSERT(work_queue_setpriority_wq(wqueue, CUSTOM_PRIORITY + 1) == OK);
  ASSERT(work_queue_priority_wq(wqueue) == CUSTOM_PRIORITY + 1);
  ASSERT(work_queue_setpriority_wq(wqueue, CUSTOM_PRIORITY) == OK);
#endif

  run_thread_start(&rthread[1], wqueue, SLEEP_TIME);
  ASSERT(work_queue_stop(wqueue) == OK);
  run_thread_join(&rthread[0], OK);
  run_thread_join(&rthread[1], -ESHUTDOWN);
  ASSERT(work_queue_free(wqueue) == OK);

  /* No thread was created: queued work is discarded */

  wqueue = work_queue_init(1);
  ASSERT(wqueue != NULL);
  memset(&work, 0, sizeof(work));
  ASSERT(work_queue_wq(wqueue, &work, run_worker, &rwork, 0) == OK);
  ASSERT(work_queue_free(wqueue) == OK);
  ASSERT(work_available(&work));

  ASSERT(sem_destroy(&rwork.done) == OK);
  ASSERT(close(rwork.fd) == OK);
  printf("wqueue_test: work_queue_run done\n");
}

static FAR void *wqueue_test_entry(FAR void *arg)
{
  FAR void *wq;
  int priority;
  int i;

  UNUSED(arg);

#ifdef CONFIG_BUILD_FLAT
  printf("wqueue_test: backend = flat\n");
#else
  printf("wqueue_test: backend = libc user\n");
#endif

#ifdef CONFIG_BUILD_FLAT
#ifdef CONFIG_SCHED_HPWORK
  printf("wqueue_test: HPWORK\n");
  wqueue_priority_test(HPWORK, NULL, CONFIG_SCHED_HPWORKPRIORITY);
  printf("wqueue_test: HPWORK done\n");
#endif

#ifdef CONFIG_SCHED_LPWORK
  printf("wqueue_test: LPWORK\n");
  wqueue_priority_test(LPWORK, NULL, CONFIG_SCHED_LPWORKPRIORITY);
  printf("wqueue_test: LPWORK done\n");
#endif
#endif

  for (i = 1; i < 3; i++)
    {
      printf("wqueue_test: custom queue, threads = %d\n", i);
      wq = work_queue_create("test", CUSTOM_PRIORITY, NULL,
                             STACKSIZE, i);
      ASSERT(wq != NULL);

      priority = work_queue_priority_wq(wq);
      printf("wqueue_test: priority = %d, expect = %d\n",
             priority, CUSTOM_PRIORITY);
      ASSERT(priority == CUSTOM_PRIORITY);

      if (i == 1)
        {
          api_validation_test(wq);
          periodic_test(wq);
          pending_replace_test(wq);
          timeleft_test(wq);
        }

      /* Only a queue of work_queue_init() can be served */

      ASSERT(work_queue_run(wq) == -EBUSY);
      sync_cancel_test(wq);

      if (i == 2)
        {
          parallel_cancel_test(wq);
        }

      wqueue_priority_test(0, wq, CUSTOM_PRIORITY);
      ASSERT(work_queue_free(wq) == OK);
      printf("wqueue_test: custom queue, threads = %d done\n", i);
    }

  multiple_queue_test();
  recursive_test();
  self_free_test();
  teardown_test();
#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_HRTIMER)
  csection_test();
#endif
  run_queue_test();

#if defined(CONFIG_BUILD_FLAT) && defined(CONFIG_WQUEUE_NOTIFIER)
  printf("wqueue_test: work notifier test start...\n");
  test_work_notifier_signal();
  test_work_notifier_teardown();
  printf("wqueue_test: work notifier test done.\n");
#endif

  return NULL;
}

static void custom_wqueue_test(void)
{
  run_test_thread(wqueue_test_entry, NULL, CUSTOM_PRIORITY, STACKSIZE);
}

#endif /* CONFIG_DISABLE_PTHREAD */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void wqueue_test(void)
{
#ifdef CONFIG_LIBC_USRWORK
  usrwork_test();
#endif

#ifndef CONFIG_DISABLE_PTHREAD
  custom_wqueue_test();
#endif
}
