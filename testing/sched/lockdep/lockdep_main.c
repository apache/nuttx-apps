/****************************************************************************
 * apps/testing/sched/lockdep/lockdep_main.c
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

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <nuttx/lockdep.h>
#include <nuttx/mutex.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define DEPTH CONFIG_DEBUG_LOCKDEP_DEPTH

/* Code addresses of a function are close after its start */

#define IN_FUNC(ip, func) \
  ((uintptr_t)(ip) - ((uintptr_t)(func) & ~1) < 4096)

#define CHECK(c) \
  do \
    { \
      if (!(c)) \
        { \
          printf("lockdep: FAIL line %d: %s\n", __LINE__, #c); \
          g_fail++; \
        } \
    } \
  while (0)

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* Two "network devices" whose locks come from one init function, like
 * the netdev d_lock in issue #20619.
 */

struct fakedev_s
{
  rmutex_t lock;
  FAR const char *name;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct fakedev_s g_wlan0;
static struct fakedev_s g_wlan1;
static mutex_t g_mutex[DEPTH + 1];
static rmutex_t g_orphan;
static mutex_t g_victim;
static sem_t g_ready;
static int g_fail;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void fakedev_init(FAR struct fakedev_s *dev, FAR const char *name)
{
  nxrmutex_init(&dev->lock);
  dev->name = name;
}

static int held(FAR struct lockdep_held_s *h)
{
  return lockdep_get_held(h, DEPTH);
}

static void get_stats(FAR struct lockdep_stats_s *stats)
{
  lockdep_get_stats(stats);
}

/* Mutexes unlocked in another order than they were locked: no report,
 * and the right entry leaves the stack.
 */

static noinline_function void test_out_of_order(void)
{
  struct lockdep_held_s h[DEPTH];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;

  printf("lockdep: out-of-order unlock\n");
  get_stats(&before);

  CHECK(nxmutex_trylock(&g_mutex[0]) == 0);
  CHECK(nxmutex_timedlock(&g_mutex[1], 1000) == 0);
  CHECK(nxmutex_lock(&g_mutex[2]) == 0);
  CHECK(held(h) == 3);
  CHECK(h[0].lock == &g_mutex[0]);
  CHECK(h[1].lock == &g_mutex[1]);
  CHECK(h[2].lock == &g_mutex[2]);

  /* Remove from the middle */

  nxmutex_unlock(&g_mutex[1]);
  CHECK(held(h) == 2);
  CHECK(h[0].lock == &g_mutex[0]);
  CHECK(h[1].lock == &g_mutex[2]);

  nxmutex_unlock(&g_mutex[0]);
  nxmutex_unlock(&g_mutex[2]);
  CHECK(held(h) == 0);

  /* The #20619 shape: lock A, B; unlock A, B */

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_lock(&g_wlan1.lock) == 0);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 1);
  CHECK(h[0].lock == &g_wlan1.lock.mutex);
  nxrmutex_unlock(&g_wlan1.lock);
  CHECK(held(h) == 0);

  get_stats(&after);
  CHECK(after.not_held == before.not_held);
  CHECK(after.overflow == before.overflow);
}

/* A recursive mutex locked three times is one entry */

static noinline_function void test_recursive(void)
{
  struct lockdep_held_s h[DEPTH];
  unsigned int count;

  printf("lockdep: rmutex recursion\n");

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_trylock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_timedlock(&g_wlan0.lock, 1000) == 0);
  CHECK(held(h) == 1);
  CHECK(h[0].lock == &g_wlan0.lock.mutex);

  /* Break and restore, as a condition variable wait does */

  CHECK(nxrmutex_breaklock(&g_wlan0.lock, &count) == 0);
  CHECK(count == 3);
  CHECK(held(h) == 0);
  CHECK(nxrmutex_restorelock(&g_wlan0.lock, count) == 0);
  CHECK(held(h) == 1);

  nxrmutex_unlock(&g_wlan0.lock);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 1);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 0);
}

/* The stack holds wlan0 then wlan1, recorded at this function's calls,
 * not inside the nxrmutex wrappers.
 */

static noinline_function void test_dump(void)
{
  struct lockdep_held_s h[DEPTH];
  int n;
  int i;

  printf("lockdep: held stack dump\n");

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_lock(&g_wlan1.lock) == 0);

  n = held(h);
  CHECK(n == 2);
  for (i = 0; i < n; i++)
    {
      FAR struct fakedev_s *dev =
        h[i].lock == &g_wlan0.lock.mutex ? &g_wlan0 :
        h[i].lock == &g_wlan1.lock.mutex ? &g_wlan1 : NULL;

      printf("lockdep:   #%d %s %p locked at %p\n", i,
             dev ? dev->name : "?", h[i].lock, h[i].ip);
      CHECK(IN_FUNC(h[i].ip, test_dump));
    }

  CHECK(h[0].lock == &g_wlan0.lock.mutex);
  CHECK(h[1].lock == &g_wlan1.lock.mutex);
  lockdep_dump();

  nxrmutex_unlock(&g_wlan1.lock);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 0);
}

/* One more mutex than the stack holds: one overflow, and the unlocks
 * all match without a "not held" report.
 */

static noinline_function void test_overflow(void)
{
  struct lockdep_held_s h[DEPTH];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  int i;

  printf("lockdep: held stack overflow\n");
  get_stats(&before);

  for (i = 0; i <= DEPTH; i++)
    {
      CHECK(nxmutex_lock(&g_mutex[i]) == 0);
    }

  CHECK(held(h) == DEPTH);

  for (i = DEPTH; i >= 0; i--)
    {
      nxmutex_unlock(&g_mutex[i]);
    }

  CHECK(held(h) == 0);
  get_stats(&after);
  CHECK(after.overflow == before.overflow + 1);
  CHECK(after.not_held == before.not_held);
  CHECK(after.max_depth >= DEPTH + 1);
}

/* Wait until lockdep has counted one more thread that exited holding a
 * mutex.  On SMP the exiting thread may still be running on another CPU.
 */

static void wait_exit_held(FAR const struct lockdep_stats_s *before)
{
  struct lockdep_stats_s after;
  int i;

  for (i = 0; i < 100; i++)
    {
      get_stats(&after);
      if (after.exit_held != before->exit_held)
        {
          break;
        }

      usleep(10000);
    }

  CHECK(after.exit_held == before->exit_held + 1);
}

/* Lock a mutex whose holder is gone: the mutex is taken over once the
 * holder's TCB is freed, and lockdep has one entry for it.
 */

static void take_over(FAR mutex_t *mutex)
{
  struct lockdep_held_s h[DEPTH];
  int ret = -ETIMEDOUT;
  int i;

  for (i = 0; i < 10 && ret == -ETIMEDOUT; i++)
    {
      ret = nxmutex_timedlock(mutex, 100);
    }

  CHECK(ret == 0);
  CHECK(held(h) == 1);
  CHECK(h[0].lock == mutex);
  nxmutex_unlock(mutex);
  CHECK(held(h) == 0);
  CHECK(!nxmutex_is_locked(mutex));
}

static FAR void *orphan_thread(FAR void *arg)
{
  nxrmutex_lock(&g_orphan);
  nxrmutex_lock(&g_orphan);
  return NULL;
}

/* A thread that exits holding a mutex is reported, and the next locker
 * takes the mutex over with a single entry and a count of 1.
 */

static noinline_function void test_exit_holding(void)
{
  struct lockdep_held_s h[DEPTH];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  pthread_t thread;
  int ret = -ETIMEDOUT;
  int i;

  printf("lockdep: thread exits holding a mutex\n");
  get_stats(&before);

  CHECK(pthread_create(&thread, NULL, orphan_thread, NULL) == 0);
  CHECK(pthread_join(thread, NULL) == 0);
  wait_exit_held(&before);

  for (i = 0; i < 10 && ret == -ETIMEDOUT; i++)
    {
      ret = nxrmutex_timedlock(&g_orphan, 100);
    }

  CHECK(ret == 0);
  CHECK(held(h) == 1);
  CHECK(h[0].lock == &g_orphan.mutex);
  CHECK(!nxrmutex_is_recursive(&g_orphan));
  nxrmutex_unlock(&g_orphan);
  CHECK(held(h) == 0);
  CHECK(!nxrmutex_is_locked(&g_orphan));

  get_stats(&after);
  CHECK(after.not_held == before.not_held);
}

/* Victims that lock g_victim and keep running at a lower priority, with
 * asynchronous cancellation, so that task_delete() and pthread_cancel()
 * end them through nxtask_terminate() instead of letting them exit.
 */

static int victim_task(int argc, FAR char *argv[])
{
  pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL);
  nxmutex_lock(&g_victim);
  sem_post(&g_ready);
  for (; ; )
    {
      sched_yield();
    }

  return 0;
}

static FAR void *victim_thread(FAR void *arg)
{
  victim_task(0, NULL);
  return NULL;
}

/* A task deleted, or a thread cancelled asynchronously, while it holds a
 * mutex is reported too.
 */

static noinline_function void test_killed_holding(void)
{
  struct lockdep_stats_s before;
  struct sched_param param;
  pthread_attr_t attr;
  pthread_t thread;
  pid_t pid;

  printf("lockdep: task deleted holding a mutex\n");
  get_stats(&before);

  pid = task_create("lockdep_victim", CONFIG_TESTING_LOCKDEP_PRIORITY - 1,
                    CONFIG_TESTING_LOCKDEP_STACKSIZE, victim_task, NULL);
  CHECK(pid > 0);
  CHECK(sem_wait(&g_ready) == 0);
  CHECK(task_delete(pid) == 0);
  wait_exit_held(&before);
  take_over(&g_victim);

  printf("lockdep: thread cancelled asynchronously holding a mutex\n");
  get_stats(&before);

  pthread_attr_init(&attr);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  param.sched_priority = CONFIG_TESTING_LOCKDEP_PRIORITY - 1;
  pthread_attr_setschedparam(&attr, &param);
  CHECK(pthread_create(&thread, &attr, victim_thread, NULL) == 0);
  pthread_attr_destroy(&attr);
  CHECK(sem_wait(&g_ready) == 0);
  CHECK(pthread_cancel(thread) == 0);
  CHECK(pthread_join(thread, NULL) == 0);
  wait_exit_held(&before);
  take_over(&g_victim);
}

/* A mutex destroyed by the thread that holds it is reported as such, and
 * not again when the thread exits.
 */

static noinline_function void test_destroy_held(void)
{
  struct lockdep_held_s h[DEPTH];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  mutex_t mutex;

  printf("lockdep: mutex destroyed while held\n");
  get_stats(&before);

  nxmutex_init(&mutex);
  CHECK(nxmutex_lock(&mutex) == 0);
  CHECK(held(h) == 1);
  nxmutex_destroy(&mutex);
  CHECK(held(h) == 0);

  get_stats(&after);
  CHECK(after.destroy_held == before.destroy_held + 1);
  CHECK(after.not_held == before.not_held);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct lockdep_held_s h[DEPTH];
  int i;

  if (argc > 1 && strcmp(argv[1], "dump") == 0)
    {
      lockdep_dump();
      return EXIT_SUCCESS;
    }

  g_fail = 0;
  fakedev_init(&g_wlan0, "wlan0");
  fakedev_init(&g_wlan1, "wlan1");
  nxrmutex_init(&g_orphan);
  nxmutex_init(&g_victim);
  sem_init(&g_ready, 0, 0);
  for (i = 0; i <= DEPTH; i++)
    {
      nxmutex_init(&g_mutex[i]);
    }

  if (held(h) != 0)
    {
      printf("lockdep: FAIL: main holds %d mutexes at start\n", held(h));
      return EXIT_FAILURE;
    }

  test_out_of_order();
  test_recursive();
  test_dump();
  test_overflow();
  test_exit_holding();
  test_killed_holding();
  test_destroy_held();

  for (i = 0; i <= DEPTH; i++)
    {
      nxmutex_destroy(&g_mutex[i]);
    }

  nxrmutex_destroy(&g_orphan);
  nxmutex_destroy(&g_victim);
  sem_destroy(&g_ready);
  nxrmutex_destroy(&g_wlan1.lock);
  nxrmutex_destroy(&g_wlan0.lock);

  printf("lockdep: %s (%d failures)\n", g_fail ? "FAILED" : "PASSED",
         g_fail);
  return g_fail ? EXIT_FAILURE : EXIT_SUCCESS;
}
