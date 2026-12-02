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
#include <nuttx/queue.h>
#include <nuttx/wdog.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Room for the mutexes that one test holds at the same time */

#define MAXHELD 4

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
static mutex_t g_mutex[3];
static rmutex_t g_orphan;
static mutex_t g_victim;
static sem_t g_ready;
static sem_t g_go;
static FAR mutex_t *g_victim_mutex;
static dq_entry_t g_bogus;
static struct wdog_s g_wdog;
#ifndef CONFIG_PTHREAD_MUTEX_UNSAFE
static pthread_mutex_t g_pmutex;
#endif
static int g_fail;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void fakedev_init(FAR struct fakedev_s *dev, FAR const char *name)
{
  nxrmutex_init(&dev->lock);
  dev->name = name;
}

typedef FAR const struct mutex_s *held_t;

static int held(FAR held_t *h)
{
  return lockdep_get_held(h, MAXHELD);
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
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;

  printf("lockdep: out-of-order unlock\n");
  get_stats(&before);

  CHECK(nxmutex_trylock(&g_mutex[0]) == 0);
  CHECK(nxmutex_timedlock(&g_mutex[1], 1000) == 0);
  CHECK(nxmutex_lock(&g_mutex[2]) == 0);
  CHECK(held(h) == 3);
  CHECK(h[0] == &g_mutex[0]);
  CHECK(h[1] == &g_mutex[1]);
  CHECK(h[2] == &g_mutex[2]);

  /* Remove from the middle */

  nxmutex_unlock(&g_mutex[1]);
  CHECK(held(h) == 2);
  CHECK(h[0] == &g_mutex[0]);
  CHECK(h[1] == &g_mutex[2]);

  nxmutex_unlock(&g_mutex[0]);
  nxmutex_unlock(&g_mutex[2]);
  CHECK(held(h) == 0);

  /* The #20619 shape: lock A, B; unlock A, B */

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_lock(&g_wlan1.lock) == 0);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 1);
  CHECK(h[0] == &g_wlan1.lock.mutex);
  nxrmutex_unlock(&g_wlan1.lock);
  CHECK(held(h) == 0);

  get_stats(&after);
  CHECK(after.not_held == before.not_held);
  CHECK(after.max_depth >= 3);
}

/* A recursive mutex locked three times is one entry */

static noinline_function void test_recursive(void)
{
  held_t h[MAXHELD];
  unsigned int count;

  printf("lockdep: rmutex recursion\n");

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_trylock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_timedlock(&g_wlan0.lock, 1000) == 0);
  CHECK(held(h) == 1);
  CHECK(h[0] == &g_wlan0.lock.mutex);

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

/* The queue holds wlan0 then wlan1, each with the backtrace of where it
 * was locked.
 */

static noinline_function void test_dump(void)
{
  held_t h[MAXHELD];
  int n;
  int i;

  printf("lockdep: held queue dump\n");

  CHECK(nxrmutex_lock(&g_wlan0.lock) == 0);
  CHECK(nxrmutex_lock(&g_wlan1.lock) == 0);

  n = held(h);
  CHECK(n == 2);
  for (i = 0; i < n; i++)
    {
      printf("lockdep:   #%d %p locked at %p\n", i, h[i],
             h[i]->backtrace[0]);
#ifdef CONFIG_SCHED_BACKTRACE
      CHECK(h[i]->backtrace[0] != NULL);
#endif
    }

  CHECK(h[0] == &g_wlan0.lock.mutex);
  CHECK(h[1] == &g_wlan1.lock.mutex);
  lockdep_dump();

  nxrmutex_unlock(&g_wlan1.lock);
  nxrmutex_unlock(&g_wlan0.lock);
  CHECK(held(h) == 0);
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
  held_t h[MAXHELD];
  int ret = -ETIMEDOUT;
  int i;

  for (i = 0; i < 10 && ret == -ETIMEDOUT; i++)
    {
      ret = nxmutex_timedlock(mutex, 100);
    }

  CHECK(ret == 0);
  CHECK(held(h) == 1);
  CHECK(h[0] == mutex);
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
  held_t h[MAXHELD];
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
  CHECK(h[0] == &g_orphan.mutex);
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

/* exit() and pthread_exit() called with a mutex held.  The other two ways
 * to end a thread are the kill cases above.
 */

static int exit_task(int argc, FAR char *argv[])
{
  nxmutex_lock(&g_victim);
  exit(0);
}

static FAR void *exit_thread(FAR void *arg)
{
  nxmutex_lock(&g_victim);
  pthread_exit(NULL);
}

static noinline_function void test_exit_calls(void)
{
  struct lockdep_stats_s before;
  pthread_t thread;
  pid_t pid;

  printf("lockdep: task calls exit() holding a mutex\n");
  get_stats(&before);

  pid = task_create("lockdep_exit", CONFIG_TESTING_LOCKDEP_PRIORITY,
                    CONFIG_TESTING_LOCKDEP_STACKSIZE, exit_task, NULL);
  CHECK(pid > 0);
  wait_exit_held(&before);
  take_over(&g_victim);

  printf("lockdep: thread calls pthread_exit() holding a mutex\n");
  get_stats(&before);

  CHECK(pthread_create(&thread, NULL, exit_thread, NULL) == 0);
  CHECK(pthread_join(thread, NULL) == 0);
  wait_exit_held(&before);
  take_over(&g_victim);
}

/* A mutex destroyed by the thread that holds it is reported as such, and
 * not again when the thread exits.
 */

static noinline_function void test_destroy_held(void)
{
  held_t h[MAXHELD];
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

/* A mutex destroyed by a thread that does not hold it is reported too,
 * and leaves the holder's queue, so that the holder's exit is not
 * reported.
 */

static FAR void *holder_thread(FAR void *arg)
{
  mutex_t mutex;
  held_t h[MAXHELD];

  nxmutex_init(&mutex);
  CHECK(nxmutex_lock(&mutex) == 0);
  CHECK(held(h) == 1);
  g_victim_mutex = &mutex;
  sem_post(&g_ready);
  sem_wait(&g_go);

  /* The main thread destroyed it */

  CHECK(held(h) == 0);
  return NULL;
}

static noinline_function void test_destroy_non_holder(void)
{
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  pthread_t thread;

  printf("lockdep: mutex destroyed by a thread that does not hold it\n");
  get_stats(&before);

  CHECK(pthread_create(&thread, NULL, holder_thread, NULL) == 0);
  CHECK(sem_wait(&g_ready) == 0);
  nxmutex_destroy(g_victim_mutex);
  sem_post(&g_go);
  CHECK(pthread_join(thread, NULL) == 0);

  get_stats(&after);
  CHECK(after.destroy_held == before.destroy_held + 1);
  CHECK(after.exit_held == before.exit_held);
  CHECK(after.not_held == before.not_held);
}

/* Initializing a mutex that is held takes it out of the queue, and is
 * reported.  Every one is counted, but only the first
 * CONFIG_DEBUG_LOCKDEP_REPORT_LIMIT of them are printed.  A mutex in memory
 * that is not cleared, like a stack, must not matter.
 */

static noinline_function void test_reinit_held(void)
{
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  mutex_t garbage;
  int i;

  printf("lockdep: mutex re-initialized while held\n");
  get_stats(&before);

  CHECK(nxmutex_lock(&g_mutex[0]) == 0);
  CHECK(held(h) == 1);
  nxmutex_init(&g_mutex[0]);
  CHECK(held(h) == 0);

  get_stats(&after);
  CHECK(after.reinit_held == before.reinit_held + 1);

  CHECK(nxmutex_lock(&g_mutex[0]) == 0);
  CHECK(held(h) == 1);
  nxmutex_unlock(&g_mutex[0]);
  CHECK(held(h) == 0);

  /* Past the limit, they are counted and not printed */

  for (i = 0; i < CONFIG_DEBUG_LOCKDEP_REPORT_LIMIT + 2; i++)
    {
      CHECK(nxmutex_lock(&g_mutex[0]) == 0);
      nxmutex_init(&g_mutex[0]);
    }

  get_stats(&after);
  CHECK(after.reinit_held == before.reinit_held +
        CONFIG_DEBUG_LOCKDEP_REPORT_LIMIT + 3);
  CHECK(held(h) == 0);

  /* Garbage in the mutex is not followed */

  memset(&garbage, 0xa5, sizeof(garbage));
  nxmutex_init(&garbage);
  CHECK(held(h) == 0);
  CHECK(nxmutex_lock(&garbage) == 0);
  CHECK(held(h) == 1);
  nxmutex_unlock(&garbage);
  nxmutex_destroy(&garbage);
  CHECK(held(h) == 0);

  get_stats(&after);
  CHECK(after.not_held == before.not_held);
}

#ifndef CONFIG_PTHREAD_MUTEX_UNSAFE

static FAR void *pthread_holder(FAR void *arg)
{
  pthread_mutex_lock(&g_pmutex);
  return NULL;
}

static void pthread_exit_holding(int robust)
{
  pthread_mutexattr_t attr;
  pthread_t thread;

  pthread_mutexattr_init(&attr);
  pthread_mutexattr_setrobust(&attr, robust);
  CHECK(pthread_mutex_init(&g_pmutex, &attr) == 0);
  pthread_mutexattr_destroy(&attr);

  CHECK(pthread_create(&thread, NULL, pthread_holder, NULL) == 0);
  CHECK(pthread_join(thread, NULL) == 0);
}

/* A robust pthread mutex held by a thread that exits is recovered by
 * pthread_mutex_inconsistent() on purpose: the next locker gets
 * EOWNERDEAD.  It is not a report.  A mutex that is not robust is.
 */

static noinline_function void test_robust_exit(void)
{
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;

  printf("lockdep: robust pthread mutex held at exit\n");
  get_stats(&before);

  pthread_exit_holding(PTHREAD_MUTEX_ROBUST);
  get_stats(&after);
  CHECK(after.exit_held == before.exit_held);
  CHECK(pthread_mutex_lock(&g_pmutex) == EOWNERDEAD);
  CHECK(held(h) == 0);
  pthread_mutex_destroy(&g_pmutex);

  printf("lockdep: stalled pthread mutex held at exit\n");
  pthread_exit_holding(PTHREAD_MUTEX_STALLED);
  get_stats(&after);
  CHECK(after.exit_held == before.exit_held + 1);
  CHECK(held(h) == 0);
  pthread_mutex_destroy(&g_pmutex);

  get_stats(&after);
  CHECK(after.not_held == before.not_held);
}

#endif

/* A node whose neighbours do not point back at it cannot be trusted: the
 * mutex was freed or overwritten while it was held.  It is reported, the
 * queue is reset, and nothing loops.  The corruption is made here by
 * pointing the node at a dq_entry_t that is not linked to it.
 */

static noinline_function void test_corrupted_unlock(void)
{
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;

  printf("lockdep: corrupted queue found at unlock\n");
  get_stats(&before);

  CHECK(nxmutex_lock(&g_mutex[1]) == 0);
  CHECK(held(h) == 1);
  g_bogus.flink = NULL;
  g_bogus.blink = NULL;
  g_mutex[1].debug.node.blink = &g_bogus;
  nxmutex_unlock(&g_mutex[1]);

  get_stats(&after);
  CHECK(after.corrupted == before.corrupted + 1);
  CHECK(held(h) == 0);
  CHECK(!nxmutex_is_locked(&g_mutex[1]));

  /* The queue works again */

  CHECK(nxmutex_lock(&g_mutex[1]) == 0);
  CHECK(held(h) == 1);
  nxmutex_unlock(&g_mutex[1]);
  CHECK(held(h) == 0);
}

static FAR void *corrupt_thread(FAR void *arg)
{
  nxmutex_lock(&g_mutex[2]);
  g_bogus.flink = NULL;
  g_bogus.blink = NULL;
  g_mutex[2].debug.node.blink = &g_bogus;
  return NULL;
}

/* The same in a thread that exits holding the mutex.  It is found by the
 * first of the next lock of the thread, which it makes while it exits, and
 * its exit.  The link that is changed is the one that nothing else writes:
 * a lock writes the flink of the last node.
 */

static noinline_function void test_corrupted_exit(void)
{
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  pthread_t thread;

  printf("lockdep: corrupted queue found at exit\n");
  get_stats(&before);

  CHECK(pthread_create(&thread, NULL, corrupt_thread, NULL) == 0);
  CHECK(pthread_join(thread, NULL) == 0);

  get_stats(&after);
  CHECK(after.corrupted == before.corrupted + 1);

  /* The mutex is still marked as held by the dead thread: initialize it
   * again, which does not look at that.
   */

  nxmutex_init(&g_mutex[2]);
  CHECK(nxmutex_lock(&g_mutex[2]) == 0);
  CHECK(held(h) == 1);
  nxmutex_unlock(&g_mutex[2]);
  CHECK(held(h) == 0);
}

/* nxsem_post() refuses a mutex from an interrupt handler, so the hook
 * is called as nxmutex_unlock() does, from a watchdog.
 */

static void irq_unlock(wdparm_t arg)
{
  lockdep_release((FAR mutex_t *)arg);
}

static noinline_function void test_irq_unlock(void)
{
  held_t h[MAXHELD];
  struct lockdep_stats_s before;
  struct lockdep_stats_s after;
  int i;

  printf("lockdep: mutex unlocked from an interrupt handler\n");
  get_stats(&before);

  CHECK(nxmutex_lock(&g_mutex[0]) == 0);
  CHECK(held(h) == 1);
  CHECK(wd_start(&g_wdog, MSEC2TICK(20), irq_unlock,
                 (wdparm_t)&g_mutex[0]) == 0);

  for (i = 0; i < 100; i++)
    {
      get_stats(&after);
      if (after.irq_unlock != before.irq_unlock)
        {
          break;
        }

      usleep(10000);
    }

  CHECK(after.irq_unlock == before.irq_unlock + 1);
  CHECK(after.not_held == before.not_held);
  CHECK(held(h) == 0);

  /* Its semaphore is still locked */

  nxmutex_init(&g_mutex[0]);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  held_t h[MAXHELD];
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
  sem_init(&g_go, 0, 0);
  for (i = 0; i < 3; i++)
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
  test_exit_holding();
  test_killed_holding();
  test_exit_calls();
  test_destroy_held();
  test_destroy_non_holder();
  test_reinit_held();
#ifndef CONFIG_PTHREAD_MUTEX_UNSAFE
  test_robust_exit();
#endif
  test_corrupted_unlock();
  test_corrupted_exit();
  test_irq_unlock();

  for (i = 0; i < 3; i++)
    {
      nxmutex_destroy(&g_mutex[i]);
    }

  nxrmutex_destroy(&g_orphan);
  nxmutex_destroy(&g_victim);
  sem_destroy(&g_ready);
  sem_destroy(&g_go);
  nxrmutex_destroy(&g_wlan1.lock);
  nxrmutex_destroy(&g_wlan0.lock);

  printf("lockdep: %s (%d failures)\n", g_fail ? "FAILED" : "PASSED",
         g_fail);
  return g_fail ? EXIT_FAILURE : EXIT_SUCCESS;
}
