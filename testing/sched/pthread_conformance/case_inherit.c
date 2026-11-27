/****************************************************************************
 * apps/testing/sched/pthread_conformance/case_inherit.c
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
 * **************************************************************************
 */

/****************************************************************************
 * Included Files
 * **************************************************************************
 */

#include <nuttx/config.h>

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ptc.h"

#ifdef CONFIG_PRIORITY_INHERITANCE

/****************************************************************************
 * Pre-processor Definitions
 * **************************************************************************
 */

/* All worker threads run below main/watchdog (default 100) so the watchdog
 * can always preempt a stalled test even on UP.  All competing threads are
 * pinned to CPU 0 under CONFIG_SMP with SCHED_FIFO so priority-based
 * preemption is deterministic.
 */

#define INH_PRIO_FENCE  45
#define INH_PRIO_LOW    55
#define INH_PRIO_MID1   60
#define INH_PRIO_MID2   65
#define INH_PRIO_MED    70
#define INH_PRIO_HIGH1  75
#define INH_PRIO_HIGH2  77
#define INH_PRIO_CEIL1  80
#define INH_PRIO_HIGH3  82
#define INH_PRIO_CEIL2  85
#define INH_PRIO_CTRL   90

#define EV_MAX          16

/****************************************************************************
 * Private Types
 * **************************************************************************
 */

struct ev_log
{
  atomic_int count;
  int        ev[EV_MAX];
};

struct log_worker_arg
{
  sem_t         *ready;
  sem_t         *go;
  struct ev_log *log;
  int            ev_id;
};

struct pi_waiter_arg
{
  sem_t           *ready;
  sem_t           *go;
  pthread_mutex_t *mtx;
  struct ev_log   *log;
  int              ev_id;
  int              err;
};

struct basic_holder_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_h;
  sem_t           *go_i;
  pthread_mutex_t *mtx;
  struct ev_log   *log;
  int              err;
};

struct chain_mid_arg
{
  sem_t           *ready;
  sem_t           *go;
  pthread_mutex_t *m1;
  pthread_mutex_t *m2;
  struct ev_log   *log;
  int              err;
};

struct chain_low_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_b;
  sem_t           *go_h;
  sem_t           *go_i;
  pthread_mutex_t *m1;
  struct ev_log   *log;
  int              err;
};

struct timeout_waiter_arg
{
  sem_t           *ready;
  sem_t           *go;
  pthread_mutex_t *mtx;
  struct ev_log   *log;
  atomic_int      *done;
  int              timeout_ms;
  int              err;
};

struct timeout_holder_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_h;
  sem_t           *go_i;
  pthread_mutex_t *mtx;
  struct ev_log   *log;
  atomic_int      *h_done;
  int              err;
};

struct timeout_rem_holder_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_h2;
  sem_t           *go_h1;
  sem_t           *go_ihi;
  sem_t           *go_imid;
  pthread_mutex_t *mtx;
  struct ev_log   *log;
  atomic_int      *h1_done;
  int              err;
};

#ifdef CONFIG_PRIORITY_PROTECT
struct mixed_pi_pp_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_w;
  sem_t           *go_ihi;
  sem_t           *go_imid;
  pthread_mutex_t *m_pi;
  pthread_mutex_t *m_pp;
  struct ev_log   *log;
  int              err;
};

struct pp_sleep_holder_arg
{
  sem_t           *ready;
  sem_t           *go_rel;
  pthread_mutex_t *m_pp;
  int              err;
};

struct pi_wait_pp_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *blocking;
  sem_t           *go_w;
  sem_t           *go_ihi;
  sem_t           *go_imid;
  pthread_mutex_t *m_pi;
  pthread_mutex_t *m_pp;
  struct ev_log   *log;
  int              err;
};

struct pp_wait_pi_a_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_w;
  sem_t           *go_itop;
  pthread_mutex_t *m_pi;
  pthread_mutex_t *m_pp;
  struct ev_log   *log;
  bool             unlock_pp_first;
  int              err;
};

struct pp_wait_pi_holder_arg
{
  sem_t           *ready;
  sem_t           *go;
  sem_t           *go_a;
  sem_t           *go_ihi;
  pthread_mutex_t *m_pi;
  struct ev_log   *log;
  int              err;
};
#endif

/****************************************************************************
 * Private Functions
 * **************************************************************************
 */

static void ev_init(struct ev_log *l)
{
  atomic_init(&l->count, 0);
  memset(l->ev, 0, sizeof(l->ev));
}

static void ev_push(struct ev_log *l, int id)
{
  int idx = atomic_fetch_add(&l->count, 1);

  if (idx < EV_MAX)
    {
      l->ev[idx] = id;
    }
}

static bool ev_match(const struct ev_log *l, const int *want, int n)
{
  int got = atomic_load(&l->count);
  int i;

  if (got != n)
    {
      return false;
    }

  for (i = 0; i < n; i++)
    {
      if (l->ev[i] != want[i])
        {
          return false;
        }
    }

  return true;
}

static void ev_fmt(const struct ev_log *l, char *buf, size_t len)
{
  int got = atomic_load(&l->count);
  size_t pos = 0;
  int i;

  if (got > EV_MAX)
    {
      got = EV_MAX;
    }

  pos += snprintf(buf + pos, len - pos, "[");
  for (i = 0; i < got && pos + 8 < len; i++)
    {
      pos += snprintf(buf + pos, len - pos, "%s%d",
                      i == 0 ? "" : ",", l->ev[i]);
    }

  snprintf(buf + pos, len - pos, "]");
}

static int spawn_fifo_cpu0(pthread_t *tid, int prio,
                           void *(*fn)(void *), void *arg)
{
  pthread_attr_t attr;
  struct sched_param sp;
  int ret;

  pthread_attr_init(&attr);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
  sp.sched_priority = prio;
  pthread_attr_setschedparam(&attr, &sp);
  pthread_attr_setstacksize(&attr, 4096);

#ifdef CONFIG_SMP
  {
    cpu_set_t set;

    CPU_ZERO(&set);
    CPU_SET(0, &set);
    pthread_attr_setaffinity_np(&attr, sizeof(set), &set);
  }
#endif

  ret = pthread_create(tid, &attr, fn, arg);
  pthread_attr_destroy(&attr);
  return ret;
}

static void *fence_worker(void *arg)
{
  (void)arg;
  return NULL;
}

static int drain_cpu0(void)
{
  pthread_t th;
  int ret;

  ret = spawn_fifo_cpu0(&th, INH_PRIO_FENCE, fence_worker, NULL);
  if (ret != 0)
    {
      return ret;
    }

  pthread_join(th, NULL);
  return 0;
}

static int init_pi_mutex(pthread_mutex_t *mtx)
{
  pthread_mutexattr_t attr;
  int ret;

  pthread_mutexattr_init(&attr);
  ret = pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);
  if (ret == 0)
    {
      ret = pthread_mutex_init(mtx, &attr);
    }

  pthread_mutexattr_destroy(&attr);
  return ret;
}

#ifdef CONFIG_PRIORITY_PROTECT
static int init_pp_mutex(pthread_mutex_t *mtx, int ceiling)
{
  pthread_mutexattr_t attr;
  int ret;

  pthread_mutexattr_init(&attr);
  ret = pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_PROTECT);
  if (ret == 0)
    {
      ret = pthread_mutexattr_setprioceiling(&attr, ceiling);
    }

  if (ret == 0)
    {
      ret = pthread_mutex_init(mtx, &attr);
    }

  pthread_mutexattr_destroy(&attr);
  return ret;
}
#endif

static void *log_worker(void *arg)
{
  struct log_worker_arg *a = (struct log_worker_arg *)arg;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ev_push(a->log, a->ev_id);
  return NULL;
}

static void *pi_waiter_worker(void *arg)
{
  struct pi_waiter_arg *a = (struct pi_waiter_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      return NULL;
    }

  ev_push(a->log, a->ev_id);
  pthread_mutex_unlock(a->mtx);
  return NULL;
}

/* ---- inherit_basic ---- */

static void *basic_holder_worker(void *arg)
{
  struct basic_holder_arg *a = (struct basic_holder_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_h);
      sem_post(a->go_i);
      return NULL;
    }

  /* Wake H (80): H preempts, blocks on mtx, and boosts us to 80. */

  sem_post(a->go_h);

  /* Wake I (70): since we are boosted to 80 > 70, I must not preempt. */

  sem_post(a->go_i);
  ev_push(a->log, 1);

  /* Unlock drops us back to 55: H (80) logs 2, I (70) logs 3, then we
   * resume at 55 and log 4.
   */

  pthread_mutex_unlock(a->mtx);
  ev_push(a->log, 4);
  return NULL;
}

/* ---- inherit_chain ---- */

static void *chain_mid_worker(void *arg)
{
  struct chain_mid_arg *a = (struct chain_mid_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->m2);
  if (ret != 0)
    {
      a->err = ret;
      return NULL;
    }

  /* Block on M1 (held by L), boosting L from 55 to 65.  Later H (80)
   * blocks on M2, boosting us to 80 and transitively boosting L to 80.
   */

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m2);
      return NULL;
    }

  /* Still boosted to 80 by H waiting on M2, so we run ahead of I (75). */

  ev_push(a->log, 2);
  pthread_mutex_unlock(a->m1);
  pthread_mutex_unlock(a->m2);

  /* After unlocking M2 we drop back to 65: H (80) logs 3, I (75) logs 4,
   * then we resume and log 5 ahead of L (55).
   */

  ev_push(a->log, 5);
  return NULL;
}

static void *chain_low_worker(void *arg)
{
  struct chain_low_arg *a = (struct chain_low_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_b);
      sem_post(a->go_h);
      sem_post(a->go_i);
      return NULL;
    }

  /* Wake B (65): B locks M2 and blocks on M1, boosting us to 65. */

  sem_post(a->go_b);

  /* Wake H (80): H blocks on M2, boosting B to 80 and transitively
   * boosting us to 80.
   */

  sem_post(a->go_h);

  /* Wake I (75): since we are transitively boosted to 80 > 75, I must
   * not preempt us before we unlock M1.
   */

  sem_post(a->go_i);
  ev_push(a->log, 1);

  pthread_mutex_unlock(a->m1);
  ev_push(a->log, 6);
  return NULL;
}

/* ---- inherit_timeout ---- */

static void *timeout_waiter_worker(void *arg)
{
  struct timeout_waiter_arg *a = (struct timeout_waiter_arg *)arg;
  struct timespec ts;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_nsec += (long)a->timeout_ms * 1000000L;
  while (ts.tv_nsec >= 1000000000L)
    {
      ts.tv_sec += 1;
      ts.tv_nsec -= 1000000000L;
    }

  ret = pthread_mutex_timedlock(a->mtx, &ts);
  if (ret == 0)
    {
      a->err = -1;
      pthread_mutex_unlock(a->mtx);
    }
  else if (ret != ETIMEDOUT)
    {
      a->err = ret;
    }

  ev_push(a->log, 2);
  atomic_store(a->done, 1);
  return NULL;
}

static uint64_t mono_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void *timeout_holder_worker(void *arg)
{
  struct timeout_holder_arg *a = (struct timeout_holder_arg *)arg;
  uint64_t start_ms;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_h);
      sem_post(a->go_i);
      return NULL;
    }

  /* Wake H (80): H blocks in timedlock, boosting us to 80. */

  sem_post(a->go_h);

  /* Wake I (70): boosted to 80 > 70, so I must not preempt us yet. */

  sem_post(a->go_i);
  ev_push(a->log, 1);

  /* Hold M until H times out.  When H times out, our PI boost must be
   * revoked (80 -> 55), allowing I (70) to preempt us and log 3 before
   * we exit this loop and log 4.
   */

  start_ms = mono_ms();
  while (atomic_load(a->h_done) == 0)
    {
      if (mono_ms() - start_ms > 500ULL)
        {
          a->err = ETIMEDOUT;
          break;
        }
    }

  ev_push(a->log, 4);
  pthread_mutex_unlock(a->mtx);
  return NULL;
}

static void *timeout_rem_holder_worker(void *arg)
{
  struct timeout_rem_holder_arg *a = (struct timeout_rem_holder_arg *)arg;
  uint64_t start_ms;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_h2);
      sem_post(a->go_h1);
      sem_post(a->go_ihi);
      sem_post(a->go_imid);
      return NULL;
    }

  /* Wake H2 (75): blocks on M, boosting us to 75. */

  sem_post(a->go_h2);

  /* Wake H1 (80): blocks in timedlock on M, boosting us to 80. */

  sem_post(a->go_h1);

  /* Wake I_hi (77) and I_mid (65): neither may preempt us at 80. */

  sem_post(a->go_ihi);
  sem_post(a->go_imid);
  ev_push(a->log, 1);

  /* Wait until H1 (80) times out and logs 2.  Our boost must drop to
   * H2's priority 75 (NOT base 55), so I_hi (77) preempts and logs 3,
   * then we resume at 75 ahead of I_mid (65) and log 4.
   */

  start_ms = mono_ms();
  while (atomic_load(a->h1_done) == 0)
    {
      if (mono_ms() - start_ms > 500ULL)
        {
          a->err = ETIMEDOUT;
          break;
        }
    }

  ev_push(a->log, 4);
  pthread_mutex_unlock(a->mtx);
  ev_push(a->log, 7);
  return NULL;
}

#ifdef CONFIG_PRIORITY_PROTECT

/* ---- inherit_mixed_protect (sub-phase A) ---- */

static void *mixed_pi_pp_worker(void *arg)
{
  struct mixed_pi_pp_arg *a = (struct mixed_pi_pp_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->m_pi);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_w);
      sem_post(a->go_ihi);
      sem_post(a->go_imid);
      return NULL;
    }

  /* W (80) blocks on M_pi -> boosts us to 80. */

  sem_post(a->go_w);

  /* Lock M_pp (ceiling 85 >= 80) -> boosts us to 85. */

  ret = pthread_mutex_lock(a->m_pp);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m_pi);
      sem_post(a->go_ihi);
      sem_post(a->go_imid);
      return NULL;
    }

  /* Neither I_hi (82) nor I_mid (70) may preempt us at 85. */

  sem_post(a->go_ihi);
  sem_post(a->go_imid);
  ev_push(a->log, 1);

  /* Unlock M_pp first: must drop 85 -> 80 (still boosted by W on M_pi),
   * NOT to base 55.  I_hi (82) preempts and logs 2, then we resume at 80
   * ahead of I_mid (70) and log 3.
   */

  pthread_mutex_unlock(a->m_pp);
  ev_push(a->log, 3);

  /* Unlock M_pi: drop 80 -> 55.  W (80) logs 4, I_mid (70) logs 5,
   * then we resume at 55 and log 6.
   */

  pthread_mutex_unlock(a->m_pi);
  ev_push(a->log, 6);
  return NULL;
}

/* ---- inherit_mixed_protect (sub-phase B) ---- */

static void *pp_sleep_holder_worker(void *arg)
{
  struct pp_sleep_holder_arg *a = (struct pp_sleep_holder_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m_pp);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->ready);
      return NULL;
    }

  sem_post(a->ready);
  while (sem_wait(a->go_rel) < 0 && errno == EINTR)
    {
    }

  pthread_mutex_unlock(a->m_pp);
  return NULL;
}

static void *pi_wait_pp_worker(void *arg)
{
  struct pi_wait_pp_arg *a = (struct pi_wait_pp_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->m_pi);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->blocking);
      sem_post(a->go_w);
      sem_post(a->go_ihi);
      sem_post(a->go_imid);
      return NULL;
    }

  /* W (75) blocks on M_pi -> boosts us to 75. */

  sem_post(a->go_w);

  /* Tell main we are about to block on held M_pp (ceiling 80 >= 75). */

  sem_post(a->blocking);
  ret = pthread_mutex_lock(a->m_pp);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m_pi);
      sem_post(a->go_ihi);
      sem_post(a->go_imid);
      return NULL;
    }

  /* Now holding M_pi (boost 75) and M_pp (ceiling 80): effective 80. */

  sem_post(a->go_ihi);
  sem_post(a->go_imid);
  ev_push(a->log, 1);

  /* Unlock M_pi first: must stay at 80 (still holding M_pp ceiling 80),
   * so neither I_hi (77) nor W (75) may preempt us.
   */

  pthread_mutex_unlock(a->m_pi);
  ev_push(a->log, 2);

  /* Unlock M_pp: drop 80 -> 55.  I_hi (77) logs 3, W (75) logs 4,
   * I_mid (65) logs 5, then we resume at 55 and log 6.
   */

  pthread_mutex_unlock(a->m_pp);
  ev_push(a->log, 6);
  return NULL;
}

/* ---- protect_mixed_inherit ---- */

static void *pp_wait_pi_a_worker(void *arg)
{
  struct pp_wait_pi_a_arg *a = (struct pp_wait_pi_a_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  /* Acquire M_pp (ceiling 80): our active priority becomes 80. */

  ret = pthread_mutex_lock(a->m_pp);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_w);
      sem_post(a->go_itop);
      return NULL;
    }

  /* Block on M_pi (held by Holder at 55): Holder must inherit our
   * ceiling-boosted active priority 80!
   */

  ret = pthread_mutex_lock(a->m_pi);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m_pp);
      sem_post(a->go_w);
      sem_post(a->go_itop);
      return NULL;
    }

  /* Now holding M_pp (ceiling 80) and M_pi.  Wake W (85), which blocks
   * on M_pi and boosts us from 80 to 85.
   */

  sem_post(a->go_w);

  /* Wake I_top (82): at 85 > 82, I_top must not preempt us. */

  sem_post(a->go_itop);
  ev_push(a->log, 2);

  if (!a->unlock_pp_first)
    {
      /* Unlock M_pi first: drop 85 -> 80 (still holding M_pp ceiling 80).
       * W (85) logs 3, I_top (82) logs 4, then we resume at 80 ahead of
       * I_hi (75) and log 5.
       */

      pthread_mutex_unlock(a->m_pi);
      ev_push(a->log, 5);

      /* Unlock M_pp: drop 80 -> 60.  I_hi (75) logs 6, we log 7,
       * Holder (55) logs 8.
       */

      pthread_mutex_unlock(a->m_pp);
      ev_push(a->log, 7);
    }
  else
    {
      /* Unlock M_pp first while W (85) waits on M_pi: must stay at 85,
       * so I_top (82) must not preempt us.
       */

      pthread_mutex_unlock(a->m_pp);
      ev_push(a->log, 3);

      /* Unlock M_pi: drop 85 -> 60.  W (85) logs 4, I_top (82) logs 5,
       * I_hi (75) logs 6, we log 7, Holder (55) logs 8.
       */

      pthread_mutex_unlock(a->m_pi);
      ev_push(a->log, 7);
    }

  return NULL;
}

static void *pp_wait_pi_holder_worker(void *arg)
{
  struct pp_wait_pi_holder_arg *a = (struct pp_wait_pi_holder_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(a->m_pi);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_a);
      sem_post(a->go_ihi);
      return NULL;
    }

  /* Wake A (60): A locks M_pp (ceiling 80) and blocks on M_pi,
   * boosting us from 55 to 80.
   */

  sem_post(a->go_a);

  /* Wake I_hi (75): since we inherited A's ceiling-elevated priority 80,
   * I_hi (75) must not preempt us before we unlock M_pi.
   */

  sem_post(a->go_ihi);
  ev_push(a->log, 1);

  pthread_mutex_unlock(a->m_pi);
  ev_push(a->log, 8);
  return NULL;
}

static int run_mixed_pi_pp_subcase(int iter)
{
  static const int want[6] =
  {
    1, 2, 3, 4, 5, 6
  };

  pthread_mutex_t m_pi;
  pthread_mutex_t m_pp;
  sem_t ready;
  sem_t go_l;
  sem_t go_w;
  sem_t go_ihi;
  sem_t go_imid;
  struct ev_log log;
  struct mixed_pi_pp_arg la;
  struct pi_waiter_arg wa;
  struct log_worker_arg ia_hi;
  struct log_worker_arg ia_mid;
  pthread_t th_l;
  pthread_t th_w;
  pthread_t th_ihi;
  pthread_t th_imid;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&go_l, 0, 0);
  sem_init(&go_w, 0, 0);
  sem_init(&go_ihi, 0, 0);
  sem_init(&go_imid, 0, 0);

  ret = init_pi_mutex(&m_pi);
  if (ret != 0)
    {
      ptc_detail("pi_pp init_pi ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  ret = init_pp_mutex(&m_pp, INH_PRIO_CEIL2);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m_pi);
      ptc_detail("pi_pp init_pp ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  la.ready   = &ready;
  la.go      = &go_l;
  la.go_w    = &go_w;
  la.go_ihi  = &go_ihi;
  la.go_imid = &go_imid;
  la.m_pi    = &m_pi;
  la.m_pp    = &m_pp;
  la.log     = &log;
  la.err     = 0;

  wa.ready   = &ready;
  wa.go      = &go_w;
  wa.mtx     = &m_pi;
  wa.log     = &log;
  wa.ev_id   = 4;
  wa.err     = 0;

  ia_hi.ready = &ready;
  ia_hi.go    = &go_ihi;
  ia_hi.log   = &log;
  ia_hi.ev_id = 2;

  ia_mid.ready = &ready;
  ia_mid.go    = &go_imid;
  ia_mid.log   = &log;
  ia_mid.ev_id = 5;

  ret = spawn_fifo_cpu0(&th_l, INH_PRIO_LOW, mixed_pi_pp_worker, &la);
  if (ret != 0)
    {
      ptc_detail("pi_pp spawn l ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_w, INH_PRIO_CEIL1, pi_waiter_worker, &wa);
  if (ret != 0)
    {
      sem_post(&go_l);
      pthread_join(th_l, NULL);
      ptc_detail("pi_pp spawn w ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_ihi, INH_PRIO_HIGH3, log_worker, &ia_hi);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_w);
      pthread_join(th_l, NULL);
      pthread_join(th_w, NULL);
      ptc_detail("pi_pp spawn ihi ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_imid, INH_PRIO_MED, log_worker, &ia_mid);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_w);
      sem_post(&go_ihi);
      pthread_join(th_l, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      ptc_detail("pi_pp spawn imid ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_w);
      sem_post(&go_ihi);
      sem_post(&go_imid);
      pthread_join(th_l, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      pthread_join(th_imid, NULL);
      ptc_detail("pi_pp drain ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_post(&go_l);

  pthread_join(th_l, NULL);
  pthread_join(th_w, NULL);
  pthread_join(th_ihi, NULL);
  pthread_join(th_imid, NULL);

  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);

  if (la.err != 0 || wa.err != 0)
    {
      ptc_detail("pi_pp err l=%d w=%d iter=%d", la.err, wa.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 6))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("pi_pp order=%s want=[1,2,3,4,5,6] iter=%d", got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);
  return 1;
}

static int run_pi_wait_pp_subcase(int iter)
{
  static const int want[6] =
  {
    1, 2, 3, 4, 5, 6
  };

  pthread_mutex_t m_pi;
  pthread_mutex_t m_pp;
  sem_t ready;
  sem_t held;
  sem_t go_rel;
  sem_t go_a;
  sem_t blocking;
  sem_t go_w;
  sem_t go_ihi;
  sem_t go_imid;
  struct ev_log log;
  struct pp_sleep_holder_arg ha;
  struct pi_wait_pp_arg aa;
  struct pi_waiter_arg wa;
  struct log_worker_arg ia_hi;
  struct log_worker_arg ia_mid;
  pthread_t th_h;
  pthread_t th_a;
  pthread_t th_w;
  pthread_t th_ihi;
  pthread_t th_imid;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&held, 0, 0);
  sem_init(&go_rel, 0, 0);
  sem_init(&go_a, 0, 0);
  sem_init(&blocking, 0, 0);
  sem_init(&go_w, 0, 0);
  sem_init(&go_ihi, 0, 0);
  sem_init(&go_imid, 0, 0);

  ret = init_pi_mutex(&m_pi);
  if (ret != 0)
    {
      ptc_detail("pi_wait_pp init_pi ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  ret = init_pp_mutex(&m_pp, INH_PRIO_CEIL1);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m_pi);
      ptc_detail("pi_wait_pp init_pp ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  ha.ready  = &held;
  ha.go_rel = &go_rel;
  ha.m_pp   = &m_pp;
  ha.err    = 0;

  aa.ready    = &ready;
  aa.go       = &go_a;
  aa.blocking = &blocking;
  aa.go_w     = &go_w;
  aa.go_ihi   = &go_ihi;
  aa.go_imid  = &go_imid;
  aa.m_pi     = &m_pi;
  aa.m_pp     = &m_pp;
  aa.log      = &log;
  aa.err      = 0;

  wa.ready = &ready;
  wa.go    = &go_w;
  wa.mtx   = &m_pi;
  wa.log   = &log;
  wa.ev_id = 4;
  wa.err   = 0;

  ia_hi.ready = &ready;
  ia_hi.go    = &go_ihi;
  ia_hi.log   = &log;
  ia_hi.ev_id = 3;

  ia_mid.ready = &ready;
  ia_mid.go    = &go_imid;
  ia_mid.log   = &log;
  ia_mid.ev_id = 5;

  ret = spawn_fifo_cpu0(&th_h, INH_PRIO_MID1, pp_sleep_holder_worker, &ha);
  if (ret != 0)
    {
      ptc_detail("pi_wait_pp spawn h ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&held);

  ret = spawn_fifo_cpu0(&th_a, INH_PRIO_LOW, pi_wait_pp_worker, &aa);
  if (ret != 0)
    {
      sem_post(&go_rel);
      pthread_join(th_h, NULL);
      ptc_detail("pi_wait_pp spawn a ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_w, INH_PRIO_HIGH1, pi_waiter_worker, &wa);
  if (ret != 0)
    {
      sem_post(&go_rel);
      sem_post(&go_a);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      ptc_detail("pi_wait_pp spawn w ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_ihi, INH_PRIO_HIGH2, log_worker, &ia_hi);
  if (ret != 0)
    {
      sem_post(&go_rel);
      sem_post(&go_a);
      sem_post(&go_w);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      ptc_detail("pi_wait_pp spawn ihi ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_imid, INH_PRIO_MID2, log_worker, &ia_mid);
  if (ret != 0)
    {
      sem_post(&go_rel);
      sem_post(&go_a);
      sem_post(&go_w);
      sem_post(&go_ihi);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      ptc_detail("pi_wait_pp spawn imid ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_rel);
      sem_post(&go_a);
      sem_post(&go_w);
      sem_post(&go_ihi);
      sem_post(&go_imid);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      pthread_join(th_imid, NULL);
      ptc_detail("pi_wait_pp drain1 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  /* Start A; wait until A is blocked on M_pp, then release Holder. */

  sem_post(&go_a);
  sem_wait(&blocking);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_rel);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      pthread_join(th_imid, NULL);
      ptc_detail("pi_wait_pp drain2 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_post(&go_rel);

  pthread_join(th_h, NULL);
  pthread_join(th_a, NULL);
  pthread_join(th_w, NULL);
  pthread_join(th_ihi, NULL);
  pthread_join(th_imid, NULL);

  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
  sem_destroy(&ready);
  sem_destroy(&held);
  sem_destroy(&go_rel);
  sem_destroy(&go_a);
  sem_destroy(&blocking);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);

  if (ha.err != 0 || aa.err != 0 || wa.err != 0)
    {
      ptc_detail("pi_wait_pp err h=%d a=%d w=%d iter=%d",
                 ha.err, aa.err, wa.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 6))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("pi_wait_pp order=%s want=[1,2,3,4,5,6] iter=%d",
                 got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&held);
  sem_destroy(&go_rel);
  sem_destroy(&go_a);
  sem_destroy(&blocking);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);
  return 1;
}

static int run_pp_wait_pi_subcase(bool unlock_pp_first, int iter)
{
  static const int want[8] =
  {
    1, 2, 3, 4, 5, 6, 7, 8
  };

  const char *label =
      unlock_pp_first ? "unlock_pp_first" : "unlock_pi_first";
  pthread_mutex_t m_pi;
  pthread_mutex_t m_pp;
  sem_t ready;
  sem_t go_h;
  sem_t go_a;
  sem_t go_w;
  sem_t go_ihi;
  sem_t go_itop;
  struct ev_log log;
  struct pp_wait_pi_holder_arg ha;
  struct pp_wait_pi_a_arg aa;
  struct pi_waiter_arg wa;
  struct log_worker_arg ia_hi;
  struct log_worker_arg ia_top;
  pthread_t th_h;
  pthread_t th_a;
  pthread_t th_w;
  pthread_t th_ihi;
  pthread_t th_itop;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&go_h, 0, 0);
  sem_init(&go_a, 0, 0);
  sem_init(&go_w, 0, 0);
  sem_init(&go_ihi, 0, 0);
  sem_init(&go_itop, 0, 0);

  ret = init_pi_mutex(&m_pi);
  if (ret != 0)
    {
      ptc_detail("%s init_pi ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  ret = init_pp_mutex(&m_pp, INH_PRIO_CEIL1);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m_pi);
      ptc_detail("%s init_pp ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  ha.ready  = &ready;
  ha.go     = &go_h;
  ha.go_a   = &go_a;
  ha.go_ihi = &go_ihi;
  ha.m_pi   = &m_pi;
  ha.log    = &log;
  ha.err    = 0;

  aa.ready           = &ready;
  aa.go              = &go_a;
  aa.go_w            = &go_w;
  aa.go_itop         = &go_itop;
  aa.m_pi            = &m_pi;
  aa.m_pp            = &m_pp;
  aa.log             = &log;
  aa.unlock_pp_first = unlock_pp_first;
  aa.err             = 0;

  wa.ready = &ready;
  wa.go    = &go_w;
  wa.mtx   = &m_pi;
  wa.log   = &log;
  wa.ev_id = unlock_pp_first ? 4 : 3;
  wa.err   = 0;

  ia_hi.ready = &ready;
  ia_hi.go    = &go_ihi;
  ia_hi.log   = &log;
  ia_hi.ev_id = 6;

  ia_top.ready = &ready;
  ia_top.go    = &go_itop;
  ia_top.log   = &log;
  ia_top.ev_id = unlock_pp_first ? 5 : 4;

  ret = spawn_fifo_cpu0(&th_h, INH_PRIO_LOW, pp_wait_pi_holder_worker, &ha);
  if (ret != 0)
    {
      ptc_detail("%s spawn h ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_a, INH_PRIO_MID1, pp_wait_pi_a_worker, &aa);
  if (ret != 0)
    {
      sem_post(&go_h);
      pthread_join(th_h, NULL);
      ptc_detail("%s spawn a ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_w, INH_PRIO_CEIL2, pi_waiter_worker, &wa);
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_a);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      ptc_detail("%s spawn w ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_ihi, INH_PRIO_HIGH1, log_worker, &ia_hi);
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_a);
      sem_post(&go_w);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      ptc_detail("%s spawn ihi ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_itop, INH_PRIO_HIGH3, log_worker, &ia_top);
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_a);
      sem_post(&go_w);
      sem_post(&go_ihi);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      ptc_detail("%s spawn itop ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_a);
      sem_post(&go_w);
      sem_post(&go_ihi);
      sem_post(&go_itop);
      pthread_join(th_h, NULL);
      pthread_join(th_a, NULL);
      pthread_join(th_w, NULL);
      pthread_join(th_ihi, NULL);
      pthread_join(th_itop, NULL);
      ptc_detail("%s drain ret=%d iter=%d", label, ret, iter);
      goto fail_mtx;
    }

  sem_post(&go_h);

  pthread_join(th_h, NULL);
  pthread_join(th_a, NULL);
  pthread_join(th_w, NULL);
  pthread_join(th_ihi, NULL);
  pthread_join(th_itop, NULL);

  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
  sem_destroy(&ready);
  sem_destroy(&go_h);
  sem_destroy(&go_a);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_itop);

  if (ha.err != 0 || aa.err != 0 || wa.err != 0)
    {
      ptc_detail("%s err h=%d a=%d w=%d iter=%d",
                 label, ha.err, aa.err, wa.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 8))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("%s order=%s want=[1,2,3,4,5,6,7,8] iter=%d",
                 label, got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&m_pp);
  pthread_mutex_destroy(&m_pi);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_h);
  sem_destroy(&go_a);
  sem_destroy(&go_w);
  sem_destroy(&go_ihi);
  sem_destroy(&go_itop);
  return 1;
}
#endif /* CONFIG_PRIORITY_PROTECT */

/****************************************************************************
 * Public Functions
 * **************************************************************************
 */

int ptc_inherit_basic(int iterations)
{
  static const int want[4] =
  {
    1, 2, 3, 4
  };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      pthread_mutex_t mtx;
      sem_t ready;
      sem_t go_l;
      sem_t go_h;
      sem_t go_i;
      struct ev_log log;
      struct basic_holder_arg la;
      struct pi_waiter_arg wa;
      struct log_worker_arg ia;
      pthread_t th_l;
      pthread_t th_h;
      pthread_t th_i;
      int ret;

      ev_init(&log);
      sem_init(&ready, 0, 0);
      sem_init(&go_l, 0, 0);
      sem_init(&go_h, 0, 0);
      sem_init(&go_i, 0, 0);

      ret = init_pi_mutex(&mtx);
      if (ret != 0)
        {
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("init_pi ret=%d iter=%d", ret, iter);
          return 1;
        }

      la.ready = &ready;
      la.go    = &go_l;
      la.go_h  = &go_h;
      la.go_i  = &go_i;
      la.mtx   = &mtx;
      la.log   = &log;
      la.err   = 0;

      wa.ready = &ready;
      wa.go    = &go_h;
      wa.mtx   = &mtx;
      wa.log   = &log;
      wa.ev_id = 2;
      wa.err   = 0;

      ia.ready = &ready;
      ia.go    = &go_i;
      ia.log   = &log;
      ia.ev_id = 3;

      ret = spawn_fifo_cpu0(&th_l, INH_PRIO_LOW, basic_holder_worker, &la);
      if (ret != 0)
        {
          pthread_mutex_destroy(&mtx);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn l ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = spawn_fifo_cpu0(&th_h, INH_PRIO_CEIL1, pi_waiter_worker, &wa);
      if (ret != 0)
        {
          sem_post(&go_l);
          pthread_join(th_l, NULL);
          pthread_mutex_destroy(&mtx);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn h ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = spawn_fifo_cpu0(&th_i, INH_PRIO_MED, log_worker, &ia);
      if (ret != 0)
        {
          sem_post(&go_l);
          sem_post(&go_h);
          pthread_join(th_l, NULL);
          pthread_join(th_h, NULL);
          pthread_mutex_destroy(&mtx);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn i ret=%d iter=%d", ret, iter);
          return 1;
        }

      sem_wait(&ready);
      sem_wait(&ready);
      sem_wait(&ready);
      ret = drain_cpu0();
      if (ret != 0)
        {
          sem_post(&go_l);
          sem_post(&go_h);
          sem_post(&go_i);
          pthread_join(th_l, NULL);
          pthread_join(th_h, NULL);
          pthread_join(th_i, NULL);
          pthread_mutex_destroy(&mtx);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("drain ret=%d iter=%d", ret, iter);
          return 1;
        }

      sem_post(&go_l);

      pthread_join(th_l, NULL);
      pthread_join(th_h, NULL);
      pthread_join(th_i, NULL);

      pthread_mutex_destroy(&mtx);
      sem_destroy(&ready);
      sem_destroy(&go_l);
      sem_destroy(&go_h);
      sem_destroy(&go_i);

      if (la.err != 0 || wa.err != 0)
        {
          ptc_detail("err l=%d h=%d iter=%d", la.err, wa.err, iter);
          return 1;
        }

      if (!ev_match(&log, want, 4))
        {
          char got[48];

          ev_fmt(&log, got, sizeof(got));
          ptc_detail("order=%s want=[1,2,3,4] iter=%d", got, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

int ptc_inherit_chain(int iterations)
{
  static const int want[6] =
  {
    1, 2, 3, 4, 5, 6
  };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      pthread_mutex_t m1;
      pthread_mutex_t m2;
      sem_t ready;
      sem_t go_l;
      sem_t go_b;
      sem_t go_h;
      sem_t go_i;
      struct ev_log log;
      struct chain_low_arg la;
      struct chain_mid_arg ba;
      struct pi_waiter_arg ha;
      struct log_worker_arg ia;
      pthread_t th_l;
      pthread_t th_b;
      pthread_t th_h;
      pthread_t th_i;
      int ret;

      ev_init(&log);
      sem_init(&ready, 0, 0);
      sem_init(&go_l, 0, 0);
      sem_init(&go_b, 0, 0);
      sem_init(&go_h, 0, 0);
      sem_init(&go_i, 0, 0);

      ret = init_pi_mutex(&m1);
      if (ret != 0)
        {
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("init m1 ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = init_pi_mutex(&m2);
      if (ret != 0)
        {
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("init m2 ret=%d iter=%d", ret, iter);
          return 1;
        }

      la.ready = &ready;
      la.go    = &go_l;
      la.go_b  = &go_b;
      la.go_h  = &go_h;
      la.go_i  = &go_i;
      la.m1    = &m1;
      la.log   = &log;
      la.err   = 0;

      ba.ready = &ready;
      ba.go    = &go_b;
      ba.m1    = &m1;
      ba.m2    = &m2;
      ba.log   = &log;
      ba.err   = 0;

      ha.ready = &ready;
      ha.go    = &go_h;
      ha.mtx   = &m2;
      ha.log   = &log;
      ha.ev_id = 3;
      ha.err   = 0;

      ia.ready = &ready;
      ia.go    = &go_i;
      ia.log   = &log;
      ia.ev_id = 4;

      ret = spawn_fifo_cpu0(&th_l, INH_PRIO_LOW, chain_low_worker, &la);
      if (ret != 0)
        {
          pthread_mutex_destroy(&m2);
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn l ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = spawn_fifo_cpu0(&th_b, INH_PRIO_MID2, chain_mid_worker, &ba);
      if (ret != 0)
        {
          sem_post(&go_l);
          pthread_join(th_l, NULL);
          pthread_mutex_destroy(&m2);
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn b ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = spawn_fifo_cpu0(&th_h, INH_PRIO_CEIL1, pi_waiter_worker, &ha);
      if (ret != 0)
        {
          sem_post(&go_l);
          sem_post(&go_b);
          pthread_join(th_l, NULL);
          pthread_join(th_b, NULL);
          pthread_mutex_destroy(&m2);
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn h ret=%d iter=%d", ret, iter);
          return 1;
        }

      ret = spawn_fifo_cpu0(&th_i, INH_PRIO_HIGH1, log_worker, &ia);
      if (ret != 0)
        {
          sem_post(&go_l);
          sem_post(&go_b);
          sem_post(&go_h);
          pthread_join(th_l, NULL);
          pthread_join(th_b, NULL);
          pthread_join(th_h, NULL);
          pthread_mutex_destroy(&m2);
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("spawn i ret=%d iter=%d", ret, iter);
          return 1;
        }

      sem_wait(&ready);
      sem_wait(&ready);
      sem_wait(&ready);
      sem_wait(&ready);
      ret = drain_cpu0();
      if (ret != 0)
        {
          sem_post(&go_l);
          sem_post(&go_b);
          sem_post(&go_h);
          sem_post(&go_i);
          pthread_join(th_l, NULL);
          pthread_join(th_b, NULL);
          pthread_join(th_h, NULL);
          pthread_join(th_i, NULL);
          pthread_mutex_destroy(&m2);
          pthread_mutex_destroy(&m1);
          sem_destroy(&ready);
          sem_destroy(&go_l);
          sem_destroy(&go_b);
          sem_destroy(&go_h);
          sem_destroy(&go_i);
          ptc_detail("drain ret=%d iter=%d", ret, iter);
          return 1;
        }

      sem_post(&go_l);

      pthread_join(th_l, NULL);
      pthread_join(th_b, NULL);
      pthread_join(th_h, NULL);
      pthread_join(th_i, NULL);

      pthread_mutex_destroy(&m2);
      pthread_mutex_destroy(&m1);
      sem_destroy(&ready);
      sem_destroy(&go_l);
      sem_destroy(&go_b);
      sem_destroy(&go_h);
      sem_destroy(&go_i);

      if (la.err != 0 || ba.err != 0 || ha.err != 0)
        {
          ptc_detail("err l=%d b=%d h=%d iter=%d",
                     la.err, ba.err, ha.err, iter);
          return 1;
        }

      if (!ev_match(&log, want, 6))
        {
          char got[48];

          ev_fmt(&log, got, sizeof(got));
          ptc_detail("order=%s want=[1,2,3,4,5,6] iter=%d", got, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

static int run_timeout_single_subcase(int iter)
{
  static const int want[4] =
  {
    1, 2, 3, 4
  };

  pthread_mutex_t mtx;
  sem_t ready;
  sem_t go_l;
  sem_t go_h;
  sem_t go_i;
  atomic_int h_done;
  struct ev_log log;
  struct timeout_holder_arg la;
  struct timeout_waiter_arg ha;
  struct log_worker_arg ia;
  pthread_t th_l;
  pthread_t th_h;
  pthread_t th_i;
  int ret;

  ev_init(&log);
  atomic_init(&h_done, 0);
  sem_init(&ready, 0, 0);
  sem_init(&go_l, 0, 0);
  sem_init(&go_h, 0, 0);
  sem_init(&go_i, 0, 0);

  ret = init_pi_mutex(&mtx);
  if (ret != 0)
    {
      ptc_detail("single init_pi ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  la.ready  = &ready;
  la.go     = &go_l;
  la.go_h   = &go_h;
  la.go_i   = &go_i;
  la.mtx    = &mtx;
  la.log    = &log;
  la.h_done = &h_done;
  la.err    = 0;

  ha.ready      = &ready;
  ha.go         = &go_h;
  ha.mtx        = &mtx;
  ha.log        = &log;
  ha.done       = &h_done;
  ha.timeout_ms = 40;
  ha.err        = 0;

  ia.ready = &ready;
  ia.go    = &go_i;
  ia.log   = &log;
  ia.ev_id = 3;

  ret = spawn_fifo_cpu0(&th_l, INH_PRIO_LOW, timeout_holder_worker, &la);
  if (ret != 0)
    {
      ptc_detail("single spawn l ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_h, INH_PRIO_CEIL1, timeout_waiter_worker, &ha);
  if (ret != 0)
    {
      sem_post(&go_l);
      pthread_join(th_l, NULL);
      ptc_detail("single spawn h ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_i, INH_PRIO_MED, log_worker, &ia);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h);
      pthread_join(th_l, NULL);
      pthread_join(th_h, NULL);
      ptc_detail("single spawn i ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h);
      sem_post(&go_i);
      pthread_join(th_l, NULL);
      pthread_join(th_h, NULL);
      pthread_join(th_i, NULL);
      ptc_detail("single drain ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_post(&go_l);

  pthread_join(th_l, NULL);
  pthread_join(th_h, NULL);
  pthread_join(th_i, NULL);

  pthread_mutex_destroy(&mtx);
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_h);
  sem_destroy(&go_i);

  if (la.err != 0 || ha.err != 0)
    {
      ptc_detail("single err l=%d h=%d iter=%d", la.err, ha.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 4))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("single order=%s want=[1,2,3,4] iter=%d", got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&mtx);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_h);
  sem_destroy(&go_i);
  return 1;
}

static int run_timeout_remaining_subcase(int iter)
{
  static const int want[7] =
  {
    1, 2, 3, 4, 5, 6, 7
  };

  pthread_mutex_t mtx;
  sem_t ready;
  sem_t go_l;
  sem_t go_h2;
  sem_t go_h1;
  sem_t go_ihi;
  sem_t go_imid;
  atomic_int h1_done;
  struct ev_log log;
  struct timeout_rem_holder_arg la;
  struct pi_waiter_arg h2a;
  struct timeout_waiter_arg h1a;
  struct log_worker_arg ia_hi;
  struct log_worker_arg ia_mid;
  pthread_t th_l;
  pthread_t th_h2;
  pthread_t th_h1;
  pthread_t th_ihi;
  pthread_t th_imid;
  int ret;

  ev_init(&log);
  atomic_init(&h1_done, 0);
  sem_init(&ready, 0, 0);
  sem_init(&go_l, 0, 0);
  sem_init(&go_h2, 0, 0);
  sem_init(&go_h1, 0, 0);
  sem_init(&go_ihi, 0, 0);
  sem_init(&go_imid, 0, 0);

  ret = init_pi_mutex(&mtx);
  if (ret != 0)
    {
      ptc_detail("rem init_pi ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  la.ready   = &ready;
  la.go      = &go_l;
  la.go_h2   = &go_h2;
  la.go_h1   = &go_h1;
  la.go_ihi  = &go_ihi;
  la.go_imid = &go_imid;
  la.mtx     = &mtx;
  la.log     = &log;
  la.h1_done = &h1_done;
  la.err     = 0;

  h2a.ready = &ready;
  h2a.go    = &go_h2;
  h2a.mtx   = &mtx;
  h2a.log   = &log;
  h2a.ev_id = 5;
  h2a.err   = 0;

  h1a.ready      = &ready;
  h1a.go         = &go_h1;
  h1a.mtx        = &mtx;
  h1a.log        = &log;
  h1a.done       = &h1_done;
  h1a.timeout_ms = 40;
  h1a.err        = 0;

  ia_hi.ready = &ready;
  ia_hi.go    = &go_ihi;
  ia_hi.log   = &log;
  ia_hi.ev_id = 3;

  ia_mid.ready = &ready;
  ia_mid.go    = &go_imid;
  ia_mid.log   = &log;
  ia_mid.ev_id = 6;

  ret = spawn_fifo_cpu0(&th_l, INH_PRIO_LOW,
                        timeout_rem_holder_worker, &la);
  if (ret != 0)
    {
      ptc_detail("rem spawn l ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_h2, INH_PRIO_HIGH1, pi_waiter_worker, &h2a);
  if (ret != 0)
    {
      sem_post(&go_l);
      pthread_join(th_l, NULL);
      ptc_detail("rem spawn h2 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_h1, INH_PRIO_CEIL1,
                        timeout_waiter_worker, &h1a);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h2);
      pthread_join(th_l, NULL);
      pthread_join(th_h2, NULL);
      ptc_detail("rem spawn h1 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_ihi, INH_PRIO_HIGH2, log_worker, &ia_hi);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h2);
      sem_post(&go_h1);
      pthread_join(th_l, NULL);
      pthread_join(th_h2, NULL);
      pthread_join(th_h1, NULL);
      ptc_detail("rem spawn ihi ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_imid, INH_PRIO_MID2, log_worker, &ia_mid);
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h2);
      sem_post(&go_h1);
      sem_post(&go_ihi);
      pthread_join(th_l, NULL);
      pthread_join(th_h2, NULL);
      pthread_join(th_h1, NULL);
      pthread_join(th_ihi, NULL);
      ptc_detail("rem spawn imid ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_l);
      sem_post(&go_h2);
      sem_post(&go_h1);
      sem_post(&go_ihi);
      sem_post(&go_imid);
      pthread_join(th_l, NULL);
      pthread_join(th_h2, NULL);
      pthread_join(th_h1, NULL);
      pthread_join(th_ihi, NULL);
      pthread_join(th_imid, NULL);
      ptc_detail("rem drain ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_post(&go_l);

  pthread_join(th_l, NULL);
  pthread_join(th_h2, NULL);
  pthread_join(th_h1, NULL);
  pthread_join(th_ihi, NULL);
  pthread_join(th_imid, NULL);

  pthread_mutex_destroy(&mtx);
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_h2);
  sem_destroy(&go_h1);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);

  if (la.err != 0 || h1a.err != 0 || h2a.err != 0)
    {
      ptc_detail("rem err l=%d h1=%d h2=%d iter=%d",
                 la.err, h1a.err, h2a.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 7))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("rem order=%s want=[1,2,3,4,5,6,7] iter=%d", got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&mtx);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_l);
  sem_destroy(&go_h2);
  sem_destroy(&go_h1);
  sem_destroy(&go_ihi);
  sem_destroy(&go_imid);
  return 1;
}

int ptc_inherit_timeout(int iterations)
{
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      if (run_timeout_single_subcase(iter) != 0)
        {
          return 1;
        }

      if (run_timeout_remaining_subcase(iter) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 6: inherit_chain_through_ceiling ---------- */

#ifdef CONFIG_PRIORITY_PROTECT
static void ctc_sem_wait(sem_t *s)
{
  while (sem_wait(s) < 0 && errno == EINTR)
    {
    }
}

static void ctc_add_ms(struct timespec *ts, long ms)
{
  ts->tv_sec += ms / 1000;
  ts->tv_nsec += (ms % 1000) * 1000000L;
  if (ts->tv_nsec >= 1000000000L)
    {
      ts->tv_sec += 1;
      ts->tv_nsec -= 1000000000L;
    }
}

/* Sub-phase A: L(55) holds M1(PI); A(60) holds M2(PI) and blocks on M1(PI)
 * (L boosted to 60); A's priority is raised to 85 while blocked on M1 (L is
 * still 60); W(80) blocks on M2(PI).  Although A(85) >= W(80) so A itself
 * needs no boost, transitive propagation must still walk M1 and boost L to
 * 85 so I(75) cannot preempt L.
 * Expected order: L(1), A acquires M1(2), A unlocks M1/M2(3), W(4),
 *                 I(5), L after unlock(6) -> [1,2,3,4,5,6].
 */

struct ctc_a_low_arg
{
  sem_t           *locked;
  sem_t           *go;
  pthread_mutex_t *m1;
  struct ev_log   *log;
  int              err;
};

struct ctc_a_mid_arg
{
  sem_t           *locked;
  pthread_mutex_t *m1;
  pthread_mutex_t *m2;
  struct ev_log   *log;
  int              err;
};

struct ctc_a_waiter_arg
{
  pthread_mutex_t *m2;
  struct ev_log   *log;
  int              err;
};

static void *ctc_a_low_fn(void *arg)
{
  struct ctc_a_low_arg *a = (struct ctc_a_low_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->locked);
      return NULL;
    }

  sem_post(a->locked);
  ctc_sem_wait(a->go);

  ev_push(a->log, 1);
  pthread_mutex_unlock(a->m1);
  ev_push(a->log, 6);
  return NULL;
}

static void *ctc_a_mid_fn(void *arg)
{
  struct ctc_a_mid_arg *a = (struct ctc_a_mid_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m2);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->locked);
      return NULL;
    }

  sem_post(a->locked);

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m2);
      return NULL;
    }

  ev_push(a->log, 2);
  pthread_mutex_unlock(a->m1);
  pthread_mutex_unlock(a->m2);
  ev_push(a->log, 3);
  return NULL;
}

static void *ctc_a_waiter_fn(void *arg)
{
  struct ctc_a_waiter_arg *a = (struct ctc_a_waiter_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m2);
  if (ret != 0)
    {
      a->err = ret;
      return NULL;
    }

  ev_push(a->log, 4);
  pthread_mutex_unlock(a->m2);
  return NULL;
}

static int run_ctc_subcase_a(int iter)
{
  static const int want[] =
    {
      1, 2, 3, 4, 5, 6
    };

  pthread_mutex_t m1;
  pthread_mutex_t m2;
  sem_t l_locked;
  sem_t a_locked;
  sem_t go_l;
  sem_t i_ready;
  sem_t go_i;
  struct ev_log log;
  struct ctc_a_low_arg la;
  struct ctc_a_mid_arg ma;
  struct ctc_a_waiter_arg wa;
  struct log_worker_arg ia;
  pthread_t tl;
  pthread_t ta;
  pthread_t tw;
  pthread_t ti;
  bool tl_ok = false;
  bool ta_ok = false;
  bool tw_ok = false;
  bool ti_ok = false;
  int ret;
  int rc = 1;

  ret = init_pi_mutex(&m1);
  if (ret != 0)
    {
      ptc_detail("ctc_a init m1=%d iter=%d", ret, iter);
      return 1;
    }

  ret = init_pi_mutex(&m2);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m1);
      ptc_detail("ctc_a init m2=%d iter=%d", ret, iter);
      return 1;
    }

  sem_init(&l_locked, 0, 0);
  sem_init(&a_locked, 0, 0);
  sem_init(&go_l, 0, 0);
  sem_init(&i_ready, 0, 0);
  sem_init(&go_i, 0, 0);
  ev_init(&log);

  la.locked = &l_locked;
  la.go = &go_l;
  la.m1 = &m1;
  la.log = &log;
  la.err = 0;

  ma.locked = &a_locked;
  ma.m1 = &m1;
  ma.m2 = &m2;
  ma.log = &log;
  ma.err = 0;

  wa.m2 = &m2;
  wa.log = &log;
  wa.err = 0;

  ia.ready = &i_ready;
  ia.go = &go_i;
  ia.log = &log;
  ia.ev_id = 5;

  ret = spawn_fifo_cpu0(&tl, INH_PRIO_LOW, ctc_a_low_fn, &la);
  if (ret != 0)
    {
      ptc_detail("ctc_a spawn l=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tl_ok = true;
  ctc_sem_wait(&l_locked);

  ret = spawn_fifo_cpu0(&ta, INH_PRIO_MID1, ctc_a_mid_fn, &ma);
  if (ret != 0)
    {
      ptc_detail("ctc_a spawn a=%d iter=%d", ret, iter);
      goto cleanup;
    }

  ta_ok = true;
  ctc_sem_wait(&a_locked);

  if (drain_cpu0() != 0)
    {
      ptc_detail("ctc_a drain1 iter=%d", iter);
      goto cleanup;
    }

  /* Raise blocked A(60) -> 85 while L is still at 60. */

  ret = pthread_setschedprio(ta, INH_PRIO_CEIL2);
  if (ret != 0)
    {
      ptc_detail("ctc_a setschedprio=%d iter=%d", ret, iter);
      goto cleanup;
    }

  /* W(80) blocks on M2(PI) held by A(85).  A needs no boost, but L must be
   * boosted transitively to 85.
   */

  ret = spawn_fifo_cpu0(&tw, INH_PRIO_CEIL1, ctc_a_waiter_fn, &wa);
  if (ret != 0)
    {
      ptc_detail("ctc_a spawn w=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tw_ok = true;

  ret = spawn_fifo_cpu0(&ti, INH_PRIO_HIGH1, log_worker, &ia);
  if (ret != 0)
    {
      ptc_detail("ctc_a spawn i=%d iter=%d", ret, iter);
      goto cleanup;
    }

  ti_ok = true;
  ctc_sem_wait(&i_ready);

  if (drain_cpu0() != 0)
    {
      ptc_detail("ctc_a drain2 iter=%d", iter);
      goto cleanup;
    }

  /* Ready L and I(75) together while main(100) holds CPU 0; L(85) must run
   * before I(75).
   */

  sem_post(&go_l);
  sem_post(&go_i);

  pthread_join(tl, NULL);
  tl_ok = false;
  pthread_join(ta, NULL);
  ta_ok = false;
  pthread_join(tw, NULL);
  tw_ok = false;
  pthread_join(ti, NULL);
  ti_ok = false;

  if (la.err != 0 || ma.err != 0 || wa.err != 0)
    {
      ptc_detail("ctc_a err l=%d a=%d w=%d iter=%d",
                 la.err, ma.err, wa.err, iter);
      goto cleanup;
    }

  if (!ev_match(&log, want, 6))
    {
      char buf[64];

      ev_fmt(&log, buf, sizeof(buf));
      ptc_detail("ctc_a order=%s want=[1,2,3,4,5,6] iter=%d", buf, iter);
      goto cleanup;
    }

  rc = 0;

cleanup:
  if (tl_ok)
    {
      sem_post(&go_l);
      pthread_join(tl, NULL);
    }

  if (ti_ok)
    {
      sem_post(&go_i);
      pthread_join(ti, NULL);
    }

  if (ta_ok)
    {
      pthread_join(ta, NULL);
    }

  if (tw_ok)
    {
      pthread_join(tw, NULL);
    }

  sem_destroy(&l_locked);
  sem_destroy(&a_locked);
  sem_destroy(&go_l);
  sem_destroy(&i_ready);
  sem_destroy(&go_i);
  pthread_mutex_destroy(&m2);
  pthread_mutex_destroy(&m1);
  return rc;
}

/* Sub-phase B: L(55) holds M1(PI); A(60) holds M_pp(ceiling 85) and M2(PI)
 * and blocks on M1(PI) (L boosted to 85); W_hi(90) timedlocks M2(+40ms)
 * (boosts A->90, L->90) and W_lo(80) blocks on M2.  When W_hi(90) times out,
 * A must restore 90->85 (M_pp ceiling) and L must transitively restore
 * 90->85 so I_top(87) preempts L(85) while L(85) still runs ahead of
 * I_mid(82).
 * Expected order: W_hi timeout(1), I_top(2), L(3), A(4), I_mid(5),
 *                 W_lo(6), A after M_pp(7), L after M1(8) -> [1..8].
 */

struct ctc_b_mid_arg
{
  sem_t           *locked;
  pthread_mutex_t *m_pp;
  pthread_mutex_t *m1;
  pthread_mutex_t *m2;
  struct ev_log   *log;
  int              err;
};

struct ctc_b_whi_arg
{
  sem_t           *timedout;
  pthread_mutex_t *m2;
  struct ev_log   *log;
  int              err;
};

static void *ctc_b_mid_fn(void *arg)
{
  struct ctc_b_mid_arg *a = (struct ctc_b_mid_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m_pp);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->locked);
      return NULL;
    }

  ret = pthread_mutex_lock(a->m2);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m_pp);
      sem_post(a->locked);
      return NULL;
    }

  sem_post(a->locked);

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      pthread_mutex_unlock(a->m2);
      pthread_mutex_unlock(a->m_pp);
      return NULL;
    }

  ev_push(a->log, 4);
  pthread_mutex_unlock(a->m1);
  pthread_mutex_unlock(a->m2);
  pthread_mutex_unlock(a->m_pp);
  ev_push(a->log, 7);
  return NULL;
}

static void *ctc_b_whi_fn(void *arg)
{
  struct ctc_b_whi_arg *a = (struct ctc_b_whi_arg *)arg;
  struct timespec ts;
  int ret;

  clock_gettime(CLOCK_REALTIME, &ts);
  ctc_add_ms(&ts, 40);
  ret = pthread_mutex_timedlock(a->m2, &ts);
  if (ret != ETIMEDOUT)
    {
      a->err = ret == 0 ? -1 : ret;
      if (ret == 0)
        {
          pthread_mutex_unlock(a->m2);
        }
    }
  else
    {
      ev_push(a->log, 1);
    }

  sem_post(a->timedout);
  return NULL;
}

static void *ctc_b_low_fn(void *arg)
{
  struct ctc_a_low_arg *a = (struct ctc_a_low_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m1);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->locked);
      return NULL;
    }

  sem_post(a->locked);
  ctc_sem_wait(a->go);

  ev_push(a->log, 3);
  pthread_mutex_unlock(a->m1);
  ev_push(a->log, 8);
  return NULL;
}

static void *ctc_b_wlo_fn(void *arg)
{
  struct ctc_a_waiter_arg *a = (struct ctc_a_waiter_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->m2);
  if (ret != 0)
    {
      a->err = ret;
      return NULL;
    }

  ev_push(a->log, 6);
  pthread_mutex_unlock(a->m2);
  return NULL;
}

static int run_ctc_subcase_b(int iter)
{
  static const int want[] =
    {
      1, 2, 3, 4, 5, 6, 7, 8
    };

  pthread_mutex_t m_pp;
  pthread_mutex_t m1;
  pthread_mutex_t m2;
  sem_t l_locked;
  sem_t a_locked;
  sem_t go_l;
  sem_t w_timedout;
  sem_t itop_ready;
  sem_t go_itop;
  sem_t imid_ready;
  sem_t go_imid;
  struct ev_log log;
  struct ctc_a_low_arg la;
  struct ctc_b_mid_arg ma;
  struct ctc_b_whi_arg wha;
  struct ctc_a_waiter_arg wla;
  struct log_worker_arg itop_a;
  struct log_worker_arg imid_a;
  pthread_t tl;
  pthread_t ta;
  pthread_t twh;
  pthread_t twl;
  pthread_t titop;
  pthread_t timid;
  bool tl_ok = false;
  bool ta_ok = false;
  bool twh_ok = false;
  bool twl_ok = false;
  bool titop_ok = false;
  bool timid_ok = false;
  int ret;
  int rc = 1;

  ret = init_pp_mutex(&m_pp, INH_PRIO_CEIL2);
  if (ret != 0)
    {
      ptc_detail("ctc_b init m_pp=%d iter=%d", ret, iter);
      return 1;
    }

  ret = init_pi_mutex(&m1);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m_pp);
      ptc_detail("ctc_b init m1=%d iter=%d", ret, iter);
      return 1;
    }

  ret = init_pi_mutex(&m2);
  if (ret != 0)
    {
      pthread_mutex_destroy(&m1);
      pthread_mutex_destroy(&m_pp);
      ptc_detail("ctc_b init m2=%d iter=%d", ret, iter);
      return 1;
    }

  sem_init(&l_locked, 0, 0);
  sem_init(&a_locked, 0, 0);
  sem_init(&go_l, 0, 0);
  sem_init(&w_timedout, 0, 0);
  sem_init(&itop_ready, 0, 0);
  sem_init(&go_itop, 0, 0);
  sem_init(&imid_ready, 0, 0);
  sem_init(&go_imid, 0, 0);
  ev_init(&log);

  la.locked = &l_locked;
  la.go = &go_l;
  la.m1 = &m1;
  la.log = &log;
  la.err = 0;

  ma.locked = &a_locked;
  ma.m_pp = &m_pp;
  ma.m1 = &m1;
  ma.m2 = &m2;
  ma.log = &log;
  ma.err = 0;

  wha.timedout = &w_timedout;
  wha.m2 = &m2;
  wha.log = &log;
  wha.err = 0;

  wla.m2 = &m2;
  wla.log = &log;
  wla.err = 0;

  itop_a.ready = &itop_ready;
  itop_a.go = &go_itop;
  itop_a.log = &log;
  itop_a.ev_id = 2;

  imid_a.ready = &imid_ready;
  imid_a.go = &go_imid;
  imid_a.log = &log;
  imid_a.ev_id = 5;

  ret = spawn_fifo_cpu0(&tl, INH_PRIO_LOW, ctc_b_low_fn, &la);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn l=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tl_ok = true;
  ctc_sem_wait(&l_locked);

  ret = spawn_fifo_cpu0(&ta, INH_PRIO_MID1, ctc_b_mid_fn, &ma);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn a=%d iter=%d", ret, iter);
      goto cleanup;
    }

  ta_ok = true;
  ctc_sem_wait(&a_locked);

  if (drain_cpu0() != 0)
    {
      ptc_detail("ctc_b drain1 iter=%d", iter);
      goto cleanup;
    }

  ret = spawn_fifo_cpu0(&twh, INH_PRIO_CTRL, ctc_b_whi_fn, &wha);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn whi=%d iter=%d", ret, iter);
      goto cleanup;
    }

  twh_ok = true;

  ret = spawn_fifo_cpu0(&twl, INH_PRIO_CEIL1, ctc_b_wlo_fn, &wla);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn wlo=%d iter=%d", ret, iter);
      goto cleanup;
    }

  twl_ok = true;

  ret = spawn_fifo_cpu0(&titop, INH_PRIO_CEIL2 + 2, log_worker, &itop_a);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn itop=%d iter=%d", ret, iter);
      goto cleanup;
    }

  titop_ok = true;
  ctc_sem_wait(&itop_ready);

  ret = spawn_fifo_cpu0(&timid, INH_PRIO_HIGH3, log_worker, &imid_a);
  if (ret != 0)
    {
      ptc_detail("ctc_b spawn imid=%d iter=%d", ret, iter);
      goto cleanup;
    }

  timid_ok = true;
  ctc_sem_wait(&imid_ready);

  /* Wait for W_hi(90) to time out on M2 so A and L restore 90->85. */

  ctc_sem_wait(&w_timedout);
  pthread_join(twh, NULL);
  twh_ok = false;

  /* Release L, I_top(87),
   * and I_mid(82) together while main(100) holds CPU 0:
   * I_top(87) must preempt L(85), and L(85) must run ahead of I_mid(82).
   */

  sem_post(&go_l);
  sem_post(&go_itop);
  sem_post(&go_imid);

  pthread_join(tl, NULL);
  tl_ok = false;
  pthread_join(ta, NULL);
  ta_ok = false;
  pthread_join(twl, NULL);
  twl_ok = false;
  pthread_join(titop, NULL);
  titop_ok = false;
  pthread_join(timid, NULL);
  timid_ok = false;

  if (la.err != 0 || ma.err != 0 || wha.err != 0 || wla.err != 0)
    {
      ptc_detail("ctc_b err l=%d a=%d wh=%d wl=%d iter=%d",
                 la.err, ma.err, wha.err, wla.err, iter);
      goto cleanup;
    }

  if (!ev_match(&log, want, 8))
    {
      char buf[64];

      ev_fmt(&log, buf, sizeof(buf));
      ptc_detail("ctc_b order=%s want=[1,2,3,4,5,6,7,8] iter=%d", buf, iter);
      goto cleanup;
    }

  rc = 0;

cleanup:
  if (tl_ok)
    {
      sem_post(&go_l);
      pthread_join(tl, NULL);
    }

  if (titop_ok)
    {
      sem_post(&go_itop);
      pthread_join(titop, NULL);
    }

  if (timid_ok)
    {
      sem_post(&go_imid);
      pthread_join(timid, NULL);
    }

  if (twh_ok)
    {
      pthread_join(twh, NULL);
    }

  if (ta_ok)
    {
      pthread_join(ta, NULL);
    }

  if (twl_ok)
    {
      pthread_join(twl, NULL);
    }

  sem_destroy(&l_locked);
  sem_destroy(&a_locked);
  sem_destroy(&go_l);
  sem_destroy(&w_timedout);
  sem_destroy(&itop_ready);
  sem_destroy(&go_itop);
  sem_destroy(&imid_ready);
  sem_destroy(&go_imid);
  pthread_mutex_destroy(&m2);
  pthread_mutex_destroy(&m1);
  pthread_mutex_destroy(&m_pp);
  return rc;
}
#endif /* CONFIG_PRIORITY_PROTECT */

int ptc_inherit_chain_through_ceiling(int iterations)
{
#ifndef CONFIG_PRIORITY_PROTECT
  (void)iterations;
  ptc_detail("CONFIG_PRIORITY_PROTECT not enabled");
  return PTC_RC_SKIP;
#else
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      if (run_ctc_subcase_a(iter) != 0)
        {
          return 1;
        }

      if (run_ctc_subcase_b(iter) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
#endif
}

int ptc_inherit_mixed_protect(int iterations)
{
#ifndef CONFIG_PRIORITY_PROTECT
  (void)iterations;
  ptc_detail("CONFIG_PRIORITY_PROTECT not enabled");
  return PTC_RC_SKIP;
#else
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      if (run_mixed_pi_pp_subcase(iter) != 0)
        {
          return 1;
        }

      if (run_pi_wait_pp_subcase(iter) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
#endif
}

int ptc_protect_mixed_inherit(int iterations)
{
#ifndef CONFIG_PRIORITY_PROTECT
  (void)iterations;
  ptc_detail("CONFIG_PRIORITY_PROTECT not enabled");
  return PTC_RC_SKIP;
#else
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      if (run_pp_wait_pi_subcase(false, iter) != 0)
        {
          return 1;
        }

      if (run_pp_wait_pi_subcase(true, iter) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
#endif
}

/* ---- inherit_counting_sem ---- */

#if defined(CONFIG_SEM_PREALLOCHOLDERS) && CONFIG_SEM_PREALLOCHOLDERS >= 3
#  define INH_COUNTSEM_HOLDERS 3
#else
#  define INH_COUNTSEM_HOLDERS 2
#endif

struct countsem_peer_arg
{
  sem_t         *csem;
  sem_t         *ready;
  sem_t         *go;
  sem_t         *done;
  struct ev_log *log;
  int            ev_before;
  int            ev_after;
  int            err;
};

struct countsem_lead_arg
{
  sem_t         *csem;
  sem_t         *ready;
  sem_t         *go;
  sem_t         *go_h;
  sem_t         *go_i;
  sem_t         *go_l0;
  sem_t         *l0_done;
  struct ev_log *log;
  int            err;
};

struct countsem_waiter_arg
{
  sem_t         *csem;
  sem_t         *ready;
  sem_t         *go;
  struct ev_log *log;
  int            ev_id;
  int            err;
};

static void *countsem_peer_worker(void *arg)
{
  struct countsem_peer_arg *a = (struct countsem_peer_arg *)arg;

  while (sem_wait(a->csem) < 0)
    {
      if (errno != EINTR)
        {
          a->err = errno;
          sem_post(a->ready);
          return NULL;
        }
    }

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  if (a->ev_before > 0)
    {
      ev_push(a->log, a->ev_before);
    }

  sem_post(a->csem);

  if (a->ev_after > 0)
    {
      ev_push(a->log, a->ev_after);
    }

  if (a->done != NULL)
    {
      sem_post(a->done);
    }

  return NULL;
}

static void *countsem_lead_worker(void *arg)
{
  struct countsem_lead_arg *a = (struct countsem_lead_arg *)arg;

  while (sem_wait(a->csem) < 0)
    {
      if (errno != EINTR)
        {
          a->err = errno;
          sem_post(a->ready);
          return NULL;
        }
    }

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  /* Wake H (80): H blocks on csem (count 0 -> -1), boosting all holders
   * (L0, L1, L2) from 55 to 80.
   */

  sem_post(a->go_h);

  /* Wake I (70): since we are boosted to 80 > 70, I must not preempt us. */

  sem_post(a->go_i);
  ev_push(a->log, 1);

  /* Wake L0 (also boosted to 80) and wait for L0 to release csem.  Because
   * L0 is boosted to 80 > 70, L0 must run ahead of I (70), log 2, and post
   * csem (waking H to log 3 and restoring all holders to 55 so I logs 4
   * before L0 logs 5).
   */

  sem_post(a->go_l0);
  while (sem_wait(a->l0_done) < 0 && errno == EINTR)
    {
    }

  sem_post(a->csem);
  return NULL;
}

static void *countsem_waiter_worker(void *arg)
{
  struct countsem_waiter_arg *a = (struct countsem_waiter_arg *)arg;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  while (sem_wait(a->csem) < 0)
    {
      if (errno != EINTR)
        {
          a->err = errno;
          return NULL;
        }
    }

  ev_push(a->log, a->ev_id);
  sem_post(a->csem);
  return NULL;
}

static int run_inherit_counting_sem_once(int iter)
{
  static const int want[5] =
    {
      1, 2, 3, 4, 5
    };

  sem_t csem;
  sem_t l0_ready;
  sem_t go_l0;
  sem_t l0_done;
#if INH_COUNTSEM_HOLDERS >= 3
  sem_t l1_ready;
  sem_t go_l1;
  pthread_t tl1;
  bool tl1_ok = false;
  struct countsem_peer_arg l1a;
#endif
  sem_t lead_ready;
  sem_t go_lead;
  sem_t h_ready;
  sem_t go_h;
  sem_t i_ready;
  sem_t go_i;
  struct ev_log log;
  struct countsem_peer_arg l0a;
  struct countsem_lead_arg leada;
  struct countsem_waiter_arg ha;
  struct log_worker_arg ia;
  pthread_t tl0;
  pthread_t tlead;
  pthread_t th;
  pthread_t ti;
  bool tl0_ok = false;
  bool tlead_ok = false;
  bool th_ok = false;
  bool ti_ok = false;
  int rc = 1;
  int ret;

  ev_init(&log);
  sem_init(&csem, 0, INH_COUNTSEM_HOLDERS);
  ret = sem_setprotocol(&csem, SEM_PRIO_INHERIT);
  if (ret != 0)
    {
      ptc_detail("sem_setprotocol err=%d iter=%d", errno, iter);
      sem_destroy(&csem);
      return 1;
    }

  sem_init(&l0_ready, 0, 0);
  sem_init(&go_l0, 0, 0);
  sem_init(&l0_done, 0, 0);
#if INH_COUNTSEM_HOLDERS >= 3
  sem_init(&l1_ready, 0, 0);
  sem_init(&go_l1, 0, 0);
#endif
  sem_init(&lead_ready, 0, 0);
  sem_init(&go_lead, 0, 0);
  sem_init(&h_ready, 0, 0);
  sem_init(&go_h, 0, 0);
  sem_init(&i_ready, 0, 0);
  sem_init(&go_i, 0, 0);

  memset(&l0a, 0, sizeof(l0a));
  l0a.csem = &csem;
  l0a.ready = &l0_ready;
  l0a.go = &go_l0;
  l0a.done = &l0_done;
  l0a.log = &log;
  l0a.ev_before = 2;
  l0a.ev_after = 5;

#if INH_COUNTSEM_HOLDERS >= 3
  memset(&l1a, 0, sizeof(l1a));
  l1a.csem = &csem;
  l1a.ready = &l1_ready;
  l1a.go = &go_l1;
  l1a.done = NULL;
  l1a.log = &log;
  l1a.ev_before = 0;
  l1a.ev_after = 0;
#endif

  memset(&leada, 0, sizeof(leada));
  leada.csem = &csem;
  leada.ready = &lead_ready;
  leada.go = &go_lead;
  leada.go_h = &go_h;
  leada.go_i = &go_i;
  leada.go_l0 = &go_l0;
  leada.l0_done = &l0_done;
  leada.log = &log;

  memset(&ha, 0, sizeof(ha));
  ha.csem = &csem;
  ha.ready = &h_ready;
  ha.go = &go_h;
  ha.log = &log;
  ha.ev_id = 3;

  ia.ready = &i_ready;
  ia.go = &go_i;
  ia.log = &log;
  ia.ev_id = 4;

  ret = spawn_fifo_cpu0(&tl0, INH_PRIO_LOW, countsem_peer_worker, &l0a);
  if (ret != 0)
    {
      ptc_detail("spawn L0 err=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tl0_ok = true;
#if INH_COUNTSEM_HOLDERS >= 3
  ret = spawn_fifo_cpu0(&tl1, INH_PRIO_LOW, countsem_peer_worker, &l1a);
  if (ret != 0)
    {
      ptc_detail("spawn L1 err=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tl1_ok = true;
#endif
  ret = spawn_fifo_cpu0(&tlead, INH_PRIO_LOW, countsem_lead_worker, &leada);
  if (ret != 0)
    {
      ptc_detail("spawn L2 err=%d iter=%d", ret, iter);
      goto cleanup;
    }

  tlead_ok = true;
  ret = spawn_fifo_cpu0(&th, INH_PRIO_CEIL1, countsem_waiter_worker, &ha);
  if (ret != 0)
    {
      ptc_detail("spawn H err=%d iter=%d", ret, iter);
      goto cleanup;
    }

  th_ok = true;
  ret = spawn_fifo_cpu0(&ti, INH_PRIO_MED, log_worker, &ia);
  if (ret != 0)
    {
      ptc_detail("spawn I err=%d iter=%d", ret, iter);
      goto cleanup;
    }

  ti_ok = true;

  sem_wait(&l0_ready);
#if INH_COUNTSEM_HOLDERS >= 3
  sem_wait(&l1_ready);
#endif
  sem_wait(&lead_ready);
  sem_wait(&h_ready);
  sem_wait(&i_ready);
  drain_cpu0();

  sem_post(&go_lead);

  pthread_join(tlead, NULL);
  tlead_ok = false;
  pthread_join(tl0, NULL);
  tl0_ok = false;
  pthread_join(th, NULL);
  th_ok = false;
  pthread_join(ti, NULL);
  ti_ok = false;
#if INH_COUNTSEM_HOLDERS >= 3
  sem_post(&go_l1);
  pthread_join(tl1, NULL);
  tl1_ok = false;
#endif

  if (l0a.err != 0 || leada.err != 0 || ha.err != 0
#if INH_COUNTSEM_HOLDERS >= 3
      || l1a.err != 0
#endif
     )
    {
      ptc_detail("worker err l0=%d lead=%d h=%d iter=%d",
                 l0a.err, leada.err, ha.err, iter);
      goto cleanup;
    }

  if (!ev_match(&log, want, 5))
    {
      char buf[64];

      ev_fmt(&log, buf, sizeof(buf));
      ptc_detail("order=%s want=[1,2,3,4,5] holders=%d iter=%d",
                 buf, INH_COUNTSEM_HOLDERS, iter);
      goto cleanup;
    }

  rc = 0;

cleanup:
  if (tlead_ok)
    {
      sem_post(&go_lead);
      sem_post(&l0_done);
      pthread_join(tlead, NULL);
    }

  if (tl0_ok)
    {
      sem_post(&go_l0);
      pthread_join(tl0, NULL);
    }

#if INH_COUNTSEM_HOLDERS >= 3
  if (tl1_ok)
    {
      sem_post(&go_l1);
      pthread_join(tl1, NULL);
    }
#endif

  if (th_ok)
    {
      sem_post(&go_h);
      sem_post(&csem);
      pthread_join(th, NULL);
    }

  if (ti_ok)
    {
      sem_post(&go_i);
      pthread_join(ti, NULL);
    }

  sem_destroy(&i_ready);
  sem_destroy(&go_i);
  sem_destroy(&h_ready);
  sem_destroy(&go_h);
  sem_destroy(&lead_ready);
  sem_destroy(&go_lead);
#if INH_COUNTSEM_HOLDERS >= 3
  sem_destroy(&l1_ready);
  sem_destroy(&go_l1);
#endif
  sem_destroy(&l0_done);
  sem_destroy(&go_l0);
  sem_destroy(&l0_ready);
  sem_destroy(&csem);
  return rc;
}

int ptc_inherit_counting_sem(int iterations)
{
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      if (run_inherit_counting_sem_once(iter) != 0)
        {
          return 1;
        }
    }

  ptc_detail("holders=%d iterations=%d", INH_COUNTSEM_HOLDERS, iterations);
  return 0;
}

#else /* !CONFIG_PRIORITY_INHERITANCE */

#define PTC_PI_DISABLED(name) \
  int name(int iterations) \
  { \
    (void)iterations; \
    ptc_detail("CONFIG_PRIORITY_INHERITANCE not enabled"); \
    return PTC_RC_SKIP; \
  }

PTC_PI_DISABLED(ptc_inherit_basic)
PTC_PI_DISABLED(ptc_inherit_chain)
PTC_PI_DISABLED(ptc_inherit_chain_through_ceiling)
PTC_PI_DISABLED(ptc_inherit_timeout)
PTC_PI_DISABLED(ptc_inherit_mixed_protect)
PTC_PI_DISABLED(ptc_protect_mixed_inherit)
PTC_PI_DISABLED(ptc_inherit_counting_sem)

#endif /* CONFIG_PRIORITY_INHERITANCE */
