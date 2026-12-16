/****************************************************************************
 * apps/testing/sched/mutexunlock/mutexunlock_main.c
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

/* A test of pthread_mutex_unlock() of a NORMAL mutex that is not robust by
 * a thread that does not hold it.  POSIX leaves this undefined; NuttX does
 * what glibc does:
 *
 *   release  A holder thread locks the mutex, a waiter thread waits in
 *            pthread_mutex_timedlock() (2 s).  The main thread unlocks the
 *            mutex: 0.  The waiter then gets the mutex: 0.  When the
 *            waiter has unlocked it, the unlock of the old holder gives
 *            EPERM.
 *   free     The same without a waiter: the waiter starts after the
 *            unlock by the main thread.
 *   pi       The release case with PTHREAD_PRIO_INHERIT (only with
 *            CONFIG_PRIORITY_INHERITANCE): the unlock by the main thread
 *            gives EPERM and the holder keeps the mutex (its own unlock
 *            gives 0).
 *
 * With CONFIG_PTHREAD_MUTEX_ROBUST a NORMAL mutex is always robust: the
 * test prints SKIP.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME "mutexunlock"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct mutexunlock_s
{
  pthread_mutex_t mutex;
  sem_t           locked;   /* The holder has the mutex */
  sem_t           go;       /* The holder may unlock now */
  bool            unlock;   /* The holder unlocks when it may go */
  int             result;   /* The result of the holder's unlock */
  int             wresult;  /* The result of the waiter's timed lock */
  sem_t           waiting;  /* The waiter is about to lock */
  int             pass;     /* Cases that passed */
  int             fail;     /* Checks that failed */
  int             failed;   /* Cases that failed */
  int             skip;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void check(FAR struct mutexunlock_s *t, FAR const char *name,
                  FAR const char *what, int got, int want)
{
  if (got == want)
    {
      printf(NAME ":   %s: %s = %d\n", name, what, got);
      return;
    }

  printf(NAME ":   %s: %s = %d, want %d\n", name, what, got, want);
  t->fail++;
}

static FAR void *holder(FAR void *arg)
{
  FAR struct mutexunlock_s *t = arg;

  t->result = pthread_mutex_lock(&t->mutex);
  sem_post(&t->locked);
  while (sem_wait(&t->go) < 0 && errno == EINTR)
    {
    }

  if (t->unlock)
    {
      t->result = pthread_mutex_unlock(&t->mutex);
    }

  return NULL;
}

static FAR void *waiter(FAR void *arg)
{
  FAR struct mutexunlock_s *t = arg;
  struct timespec abstime;

  clock_gettime(CLOCK_REALTIME, &abstime);
  abstime.tv_sec += 2;
  sem_post(&t->waiting);
  t->wresult = pthread_mutex_timedlock(&t->mutex, &abstime);
  if (t->wresult == 0)
    {
      pthread_mutex_unlock(&t->mutex);
    }

  return NULL;
}

static int start(FAR struct mutexunlock_s *t, int protocol,
                 FAR pthread_t *thread)
{
  pthread_mutexattr_t attr;
  int ret;

  pthread_mutexattr_init(&attr);
#ifdef CONFIG_PTHREAD_MUTEX_TYPES
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_NORMAL);
#endif
#ifdef CONFIG_PTHREAD_MUTEX_BOTH
  pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_STALLED);
#endif
  ret = pthread_mutexattr_setprotocol(&attr, protocol);
  if (ret == 0)
    {
      ret = pthread_mutex_init(&t->mutex, &attr);
    }

  pthread_mutexattr_destroy(&attr);
  if (ret != 0)
    {
      return ret;
    }

  sem_init(&t->locked, 0, 0);
  sem_init(&t->go, 0, 0);
  t->unlock = false;
  t->result = -1;
  ret = pthread_create(thread, NULL, holder, t);
  if (ret == 0)
    {
      while (sem_wait(&t->locked) < 0 && errno == EINTR)
        {
        }
    }

  return ret;
}

static void finish(FAR struct mutexunlock_s *t, pthread_t thread,
                   bool unlock)
{
  t->unlock = unlock;
  sem_post(&t->go);
  pthread_join(thread, NULL);
  sem_destroy(&t->locked);
  sem_destroy(&t->go);
}

static void verdict(FAR struct mutexunlock_s *t, FAR const char *name,
                    int fail)
{
  if (t->fail == fail)
    {
      printf(NAME ": PASS %s\n", name);
      t->pass++;
    }
  else
    {
      printf(NAME ": FAIL %s\n", name);
      t->failed++;
    }
}

/* release (wait true): the waiter waits in the lock when the main thread
 * unlocks the mutex.  free (wait false): the waiter starts after it.
 */

static void case_release(FAR struct mutexunlock_s *t, bool wait)
{
  FAR const char *name = wait ? "release" : "free";
  pthread_t thread;
  pthread_t wthread;
  int fail = t->fail;
  int wret = -1;
  int ret;

  ret = start(t, PTHREAD_PRIO_NONE, &thread);
  if (ret != 0)
    {
      printf(NAME ": SKIP %s: no mutex or thread (%d)\n", name, ret);
      t->skip++;
      return;
    }

  t->wresult = -1;
  sem_init(&t->waiting, 0, 0);
  if (wait)
    {
      wret = pthread_create(&wthread, NULL, waiter, t);
      if (wret == 0)
        {
          while (sem_wait(&t->waiting) < 0 && errno == EINTR)
            {
            }

          /* Let the waiter block in pthread_mutex_timedlock() */

          usleep(200000);
        }
    }

  check(t, name, "unlock by another thread", t->result == 0 ?
        pthread_mutex_unlock(&t->mutex) : -1, 0);

  if (!wait)
    {
      wret = pthread_create(&wthread, NULL, waiter, t);
    }

  if (wret == 0)
    {
      pthread_join(wthread, NULL);
    }

  sem_destroy(&t->waiting);
  check(t, name, "timed lock of the waiter", t->wresult, 0);

  /* Without the release the holder still has the mutex: then its unlock
   * is not tried.
   */

  if (t->fail == fail)
    {
      finish(t, thread, true);
      check(t, name, "unlock by the old holder", t->result, EPERM);
    }
  else
    {
      finish(t, thread, false);
    }

  pthread_mutex_destroy(&t->mutex);
  verdict(t, name, fail);
}

static void case_pi(FAR struct mutexunlock_s *t)
{
#ifdef CONFIG_PRIORITY_INHERITANCE
  pthread_t thread;
  int fail = t->fail;
  int ret;

  ret = start(t, PTHREAD_PRIO_INHERIT, &thread);
  if (ret != 0)
    {
      printf(NAME ": SKIP pi: no mutex or thread (%d)\n", ret);
      t->skip++;
      return;
    }

  check(t, "pi", "unlock by another thread", pthread_mutex_unlock(&t->mutex),
        EPERM);
  finish(t, thread, true);
  check(t, "pi", "unlock by the holder", t->result, 0);
  pthread_mutex_destroy(&t->mutex);
  verdict(t, "pi", fail);
#else
  printf(NAME ": SKIP pi: no CONFIG_PRIORITY_INHERITANCE\n");
  t->skip++;
#endif
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct mutexunlock_s t;

  memset(&t, 0, sizeof(t));
#ifdef CONFIG_PTHREAD_MUTEX_ROBUST
  printf(NAME ": SKIP, a NORMAL mutex is always robust here\n");
  t.skip++;
#else
  case_release(&t, true);
  case_release(&t, false);
  case_pi(&t);
#endif

  printf(NAME ": %s, %d passed, %d failed, %d skipped\n",
         t.fail == 0 ? "PASS" : "FAIL", t.pass, t.failed, t.skip);
  return t.fail != 0;
}
