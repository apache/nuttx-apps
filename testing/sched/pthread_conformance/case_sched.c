/****************************************************************************
 * apps/testing/sched/pthread_conformance/case_sched.c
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

#include "ptc.h"

/****************************************************************************
 * Pre-processor Definitions
 * **************************************************************************
 */

/* All threads run below main/watchdog (default 100) so the watchdog can
 * always preempt a stalled test even on UP.  All competing threads are
 * pinned to CPU 0 under CONFIG_SMP with SCHED_FIFO so priority preemption
 * and per-priority FIFO queue order are deterministic.
 */

#define SCHED_PRIO_FENCE  45
#define SCHED_PRIO_LOW    55
#define SCHED_PRIO_MID    60
#define SCHED_PRIO_BASE   65
#define SCHED_PRIO_HIGH   70
#define SCHED_PRIO_HIGHER 75
#define SCHED_PRIO_CEIL   80
#define SCHED_PRIO_CTRL   85

#define EV_MAX            16

/****************************************************************************
 * Private Types
 * **************************************************************************
 */

struct ev_log
{
  atomic_int count;
  int        ev[EV_MAX];
};

struct wait_log_arg
{
  sem_t         *ready;
  sem_t         *go;
  struct ev_log *log;
  int            ev_id;
};

struct self_setprio_arg
{
  sem_t         *go_p1;
  sem_t         *go_p2;
  struct ev_log *log;
  int            target_prio;
  int            err;
};

#ifdef CONFIG_PRIORITY_PROTECT
struct pp_setprio_arg
{
  pthread_mutex_t *mtx;
  sem_t           *go_h;
  sem_t           *go_p1;
  struct ev_log   *log;
  int              target_prio;
  int              err;
};
#endif

#ifdef CONFIG_PRIORITY_INHERITANCE
struct pi_setprio_arg
{
  pthread_mutex_t *mtx;
  sem_t           *go_w;
  sem_t           *go_h;
  sem_t           *go_p1;
  struct ev_log   *log;
  int              target_prio;
  int              err;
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
#endif

struct ctrl_rtr_arg
{
  int           t_init_prio;
  int           p_prio;
  int           t_new_prio;
  bool          use_setparam;
  bool          t_first;
  struct ev_log log;
  int           err;
};

struct exiter_arg
{
  sem_t           *ready;
  sem_t           *go;
  pthread_mutex_t *mtx;
  bool             do_setparam;
  int              prio;
};

struct peer_ctrl_arg
{
  int           exiter_prio;
  bool          do_setparam;
  struct ev_log log;
  int           err;
};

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

/* Guarantee all higher-priority workers pinned to CPU 0 have finished
 * their startup (including blocking in sem_wait(go)) without using timers.
 */

static int drain_cpu0(void)
{
  pthread_t th;
  int ret;

  ret = spawn_fifo_cpu0(&th, SCHED_PRIO_FENCE, fence_worker, NULL);
  if (ret != 0)
    {
      return ret;
    }

  pthread_join(th, NULL);
  return 0;
}

static void *wait_and_log(void *arg)
{
  struct wait_log_arg *a = (struct wait_log_arg *)arg;

  if (a->ready != NULL)
    {
      sem_post(a->ready);
    }

  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  ev_push(a->log, a->ev_id);
  return NULL;
}

static void *self_setprio_worker(void *arg)
{
  struct self_setprio_arg *a = (struct self_setprio_arg *)arg;

  sem_post(a->go_p1);
  sem_post(a->go_p2);

  a->err = pthread_setschedprio(pthread_self(), a->target_prio);
  ev_push(a->log, 1);
  return NULL;
}

#ifdef CONFIG_PRIORITY_PROTECT
static void *pp_setprio_worker(void *arg)
{
  struct pp_setprio_arg *a = (struct pp_setprio_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_h);
      sem_post(a->go_p1);
      return NULL;
    }

  /* With ceiling 80 active, neither H (75) nor P1 (55) may preempt. */

  sem_post(a->go_h);
  sem_post(a->go_p1);

  /* Lower base priority while holding ceiling 80: effective priority must
   * remain 80 until unlock, so H (75) must not preempt yet.
   */

  ret = pthread_setschedprio(pthread_self(), a->target_prio);
  if (ret != 0)
    {
      a->err = ret;
    }

  ev_push(a->log, 1);

  /* Unlock drops effective priority 80 -> 55: H (75) preempts and logs 2,
   * then this thread (placed at head of 55) resumes and logs 3 ahead of
   * P1 (55) which logs 4.
   */

  pthread_mutex_unlock(a->mtx);
  ev_push(a->log, 3);
  return NULL;
}
#endif

#ifdef CONFIG_PRIORITY_INHERITANCE
static void *pi_waiter_worker(void *arg)
{
  struct pi_waiter_arg *a = (struct pi_waiter_arg *)arg;
  int ret;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  /* Block on the held PI mutex, boosting its owner to SCHED_PRIO_CEIL. */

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

static void *pi_setprio_worker(void *arg)
{
  struct pi_setprio_arg *a = (struct pi_setprio_arg *)arg;
  int ret;

  ret = pthread_mutex_lock(a->mtx);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(a->go_w);
      sem_post(a->go_h);
      sem_post(a->go_p1);
      return NULL;
    }

  /* Wake W (80): W preempts immediately, blocks on mtx, and boosts this
   * thread's effective priority to 80 before returning control here.
   */

  sem_post(a->go_w);

  /* With PI boost 80 active, neither H (75) nor P1 (55) may preempt. */

  sem_post(a->go_h);
  sem_post(a->go_p1);

  /* Lower base priority while PI-boosted to 80: effective priority must
   * remain 80 until unlock, so H (75) must not preempt yet.
   */

  ret = pthread_setschedprio(pthread_self(), a->target_prio);
  if (ret != 0)
    {
      a->err = ret;
    }

  ev_push(a->log, 1);

  /* Unlock releases the PI boost (80 -> 55) and wakes W (80): W logs 2,
   * H (75) logs 3, then this thread (placed at head of 55) resumes and
   * logs 4 ahead of P1 (55) which logs 5.
   */

  pthread_mutex_unlock(a->mtx);
  ev_push(a->log, 4);
  return NULL;
}
#endif

static void *ctrl_rtr_worker(void *arg)
{
  struct ctrl_rtr_arg *a = (struct ctrl_rtr_arg *)arg;
  sem_t ready;
  sem_t go_t;
  sem_t go_p1;
  sem_t go_p2;
  struct wait_log_arg wa_t;
  struct wait_log_arg wa_p1;
  struct wait_log_arg wa_p2;
  pthread_t th_t;
  pthread_t th_p1;
  pthread_t th_p2;
  int ret;

  sem_init(&ready, 0, 0);
  sem_init(&go_t, 0, 0);
  sem_init(&go_p1, 0, 0);
  sem_init(&go_p2, 0, 0);

  wa_t.ready  = &ready;
  wa_t.go     = &go_t;
  wa_t.log    = &a->log;
  wa_t.ev_id  = 1;

  wa_p1.ready = &ready;
  wa_p1.go    = &go_p1;
  wa_p1.log   = &a->log;
  wa_p1.ev_id = 2;

  wa_p2.ready = &ready;
  wa_p2.go    = &go_p2;
  wa_p2.log   = &a->log;
  wa_p2.ev_id = 3;

  ret = spawn_fifo_cpu0(&th_t, a->t_init_prio, wait_and_log, &wa_t);
  if (ret != 0)
    {
      a->err = ret;
      goto out_sems;
    }

  ret = spawn_fifo_cpu0(&th_p1, a->p_prio, wait_and_log, &wa_p1);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(&go_t);
      pthread_join(th_t, NULL);
      goto out_sems;
    }

  ret = spawn_fifo_cpu0(&th_p2, a->p_prio, wait_and_log, &wa_p2);
  if (ret != 0)
    {
      a->err = ret;
      sem_post(&go_t);
      sem_post(&go_p1);
      pthread_join(th_t, NULL);
      pthread_join(th_p1, NULL);
      goto out_sems;
    }

  /* Wait until all three workers are blocked on their go semaphores.
   * The final sem_post(&ready) preempts the last worker before it enters
   * sem_wait(go), so drain CPU 0 via a lower-priority fence thread.
   */

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      a->err = ret;
      sem_post(&go_t);
      sem_post(&go_p1);
      sem_post(&go_p2);
      pthread_join(th_t, NULL);
      pthread_join(th_p1, NULL);
      pthread_join(th_p2, NULL);
      goto out_sems;
    }

  /* Make all three ready on CPU 0 while this controller runs at 85. */

  if (a->t_first)
    {
      sem_post(&go_t);
      sem_post(&go_p1);
      sem_post(&go_p2);
    }
  else
    {
      sem_post(&go_p1);
      sem_post(&go_p2);
      sem_post(&go_t);
    }

  /* Change T's priority while T, P1, P2 are all ready-to-run. */

  if (a->use_setparam)
    {
      struct sched_param sp;

      memset(&sp, 0, sizeof(sp));
      sp.sched_priority = a->t_new_prio;
      if (sched_setparam((pid_t)th_t, &sp) != 0)
        {
          a->err = errno;
        }
    }
  else
    {
      a->err = pthread_setschedprio(th_t, a->t_new_prio);
    }

  /* Block in pthread_join so the ready queue drains in FIFO order. */

  pthread_join(th_t, NULL);
  pthread_join(th_p1, NULL);
  pthread_join(th_p2, NULL);

out_sems:
  sem_destroy(&ready);
  sem_destroy(&go_t);
  sem_destroy(&go_p1);
  sem_destroy(&go_p2);
  return NULL;
}

static void *exiter_worker(void *arg)
{
  struct exiter_arg *a = (struct exiter_arg *)arg;
  struct sched_param sp;
  int policy;

  sem_post(a->ready);
  while (sem_wait(a->go) < 0 && errno == EINTR)
    {
    }

  /* Exercise mutex lock/unlock, sched_setparam (optional), and thread exit
   * (pending-task merge on exit).
   */

  pthread_mutex_lock(a->mtx);
  pthread_getschedparam(pthread_self(), &policy, &sp);
  pthread_mutex_unlock(a->mtx);

  if (a->do_setparam)
    {
      memset(&sp, 0, sizeof(sp));
      sp.sched_priority = a->prio;
      sched_setparam(0, &sp);
    }

  pthread_exit(NULL);
  return NULL;
}

static void *peer_ctrl_worker(void *arg)
{
  struct peer_ctrl_arg *a = (struct peer_ctrl_arg *)arg;
  sem_t ready;
  sem_t go_e;
  sem_t go_p[4];
  pthread_mutex_t mtx;
  struct exiter_arg ea;
  struct wait_log_arg wa[4];
  pthread_t th_e;
  pthread_t th_p[4];
  int i;
  int ret;

  sem_init(&ready, 0, 0);
  sem_init(&go_e, 0, 0);
  pthread_mutex_init(&mtx, NULL);

  for (i = 0; i < 4; i++)
    {
      sem_init(&go_p[i], 0, 0);
      wa[i].ready = &ready;
      wa[i].go    = &go_p[i];
      wa[i].log   = &a->log;
      wa[i].ev_id = i + 1;
    }

  ea.ready       = &ready;
  ea.go          = &go_e;
  ea.mtx         = &mtx;
  ea.do_setparam = a->do_setparam;
  ea.prio        = a->exiter_prio;

  ret = spawn_fifo_cpu0(&th_e, a->exiter_prio, exiter_worker, &ea);
  if (ret != 0)
    {
      a->err = ret;
      goto out_cleanup;
    }

  for (i = 0; i < 4; i++)
    {
      ret = spawn_fifo_cpu0(&th_p[i], SCHED_PRIO_MID, wait_and_log, &wa[i]);
      if (ret != 0)
        {
          int j;

          a->err = ret;
          sem_post(&go_e);
          pthread_join(th_e, NULL);
          for (j = 0; j < i; j++)
            {
              sem_post(&go_p[j]);
              pthread_join(th_p[j], NULL);
            }

          goto out_cleanup;
        }
    }

  for (i = 0; i < 5; i++)
    {
      sem_wait(&ready);
    }

  ret = drain_cpu0();
  if (ret != 0)
    {
      a->err = ret;
      sem_post(&go_e);
      for (i = 0; i < 4; i++)
        {
          sem_post(&go_p[i]);
        }

      pthread_join(th_e, NULL);
      for (i = 0; i < 4; i++)
        {
          pthread_join(th_p[i], NULL);
        }

      goto out_cleanup;
    }

  if (a->exiter_prio == SCHED_PRIO_MID)
    {
      /* Put E at head of 60, followed by P1..P4 in order. */

      sem_post(&go_e);
      for (i = 0; i < 4; i++)
        {
          sem_post(&go_p[i]);
        }
    }
  else
    {
      /* Put P1..P4 ready at 60, then E at 70 ahead of them. */

      for (i = 0; i < 4; i++)
        {
          sem_post(&go_p[i]);
        }

      sem_post(&go_e);
    }

  /* Block waiting for E to run, lock/unlock, and exit. */

  pthread_join(th_e, NULL);

  /* Now drain P1..P4; their FIFO order must be preserved. */

  for (i = 0; i < 4; i++)
    {
      pthread_join(th_p[i], NULL);
    }

out_cleanup:
  for (i = 0; i < 4; i++)
    {
      sem_destroy(&go_p[i]);
    }

  pthread_mutex_destroy(&mtx);
  sem_destroy(&go_e);
  sem_destroy(&ready);
  return NULL;
}

static int run_rtr_case(const char *label, int t_init, int p_prio,
                        int t_new, bool use_setparam, bool t_first,
                        const int *want, int iter)
{
  struct ctrl_rtr_arg a;
  pthread_t ctrl;
  int ret;

  memset(&a, 0, sizeof(a));
  a.t_init_prio  = t_init;
  a.p_prio       = p_prio;
  a.t_new_prio   = t_new;
  a.use_setparam = use_setparam;
  a.t_first      = t_first;
  ev_init(&a.log);

  ret = spawn_fifo_cpu0(&ctrl, SCHED_PRIO_CTRL, ctrl_rtr_worker, &a);
  if (ret != 0)
    {
      ptc_detail("%s spawn ctrl ret=%d iter=%d", label, ret, iter);
      return 1;
    }

  pthread_join(ctrl, NULL);

  if (a.err != 0)
    {
      ptc_detail("%s err=%d iter=%d", label, a.err, iter);
      return 1;
    }

  if (!ev_match(&a.log, want, 3))
    {
      char got[48];

      ev_fmt(&a.log, got, sizeof(got));
      ptc_detail("%s order=%s want=[%d,%d,%d] iter=%d",
                 label, got, want[0], want[1], want[2], iter);
      return 1;
    }

  return 0;
}

static int run_self_case(const char *label, int init_prio, int target_prio,
                         int iter)
{
  static const int want[3] =
  {
    1, 2, 3
  };

  sem_t ready;
  sem_t go_p1;
  sem_t go_p2;
  struct ev_log log;
  struct wait_log_arg wa1;
  struct wait_log_arg wa2;
  struct self_setprio_arg sa;
  pthread_t th_a;
  pthread_t th_p1;
  pthread_t th_p2;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&go_p1, 0, 0);
  sem_init(&go_p2, 0, 0);

  wa1.ready = &ready;
  wa1.go    = &go_p1;
  wa1.log   = &log;
  wa1.ev_id = 2;

  wa2.ready = &ready;
  wa2.go    = &go_p2;
  wa2.log   = &log;
  wa2.ev_id = 3;

  ret = spawn_fifo_cpu0(&th_p1, target_prio, wait_and_log, &wa1);
  if (ret != 0)
    {
      ptc_detail("%s spawn p1 ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  ret = spawn_fifo_cpu0(&th_p2, target_prio, wait_and_log, &wa2);
  if (ret != 0)
    {
      sem_post(&go_p1);
      pthread_join(th_p1, NULL);
      ptc_detail("%s spawn p2 ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_p1);
      sem_post(&go_p2);
      pthread_join(th_p1, NULL);
      pthread_join(th_p2, NULL);
      ptc_detail("%s drain ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  sa.go_p1       = &go_p1;
  sa.go_p2       = &go_p2;
  sa.log         = &log;
  sa.target_prio = target_prio;
  sa.err         = 0;

  ret = spawn_fifo_cpu0(&th_a, init_prio, self_setprio_worker, &sa);
  if (ret != 0)
    {
      sem_post(&go_p1);
      sem_post(&go_p2);
      pthread_join(th_p1, NULL);
      pthread_join(th_p2, NULL);
      ptc_detail("%s spawn a ret=%d iter=%d", label, ret, iter);
      goto fail_sems;
    }

  pthread_join(th_a, NULL);
  pthread_join(th_p1, NULL);
  pthread_join(th_p2, NULL);

  sem_destroy(&ready);
  sem_destroy(&go_p1);
  sem_destroy(&go_p2);

  if (sa.err != 0)
    {
      ptc_detail("%s setschedprio err=%d iter=%d", label, sa.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 3))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("%s order=%s want=[1,2,3] iter=%d", label, got, iter);
      return 1;
    }

  return 0;

fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_p1);
  sem_destroy(&go_p2);
  return 1;
}

#ifdef CONFIG_PRIORITY_PROTECT
static int run_pp_lower_case(int iter)
{
  static const int want[4] =
  {
    1, 2, 3, 4
  };

  pthread_mutexattr_t mattr;
  pthread_mutex_t mtx;
  sem_t ready;
  sem_t go_h;
  sem_t go_p1;
  struct ev_log log;
  struct wait_log_arg wa_h;
  struct wait_log_arg wa_p1;
  struct pp_setprio_arg pa;
  pthread_t th_a;
  pthread_t th_h;
  pthread_t th_p1;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&go_h, 0, 0);
  sem_init(&go_p1, 0, 0);

  pthread_mutexattr_init(&mattr);
  pthread_mutexattr_setprotocol(&mattr, PTHREAD_PRIO_PROTECT);
  pthread_mutexattr_setprioceiling(&mattr, SCHED_PRIO_CEIL);
  ret = pthread_mutex_init(&mtx, &mattr);
  pthread_mutexattr_destroy(&mattr);
  if (ret != 0)
    {
      ptc_detail("pp mutex_init ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  wa_h.ready  = &ready;
  wa_h.go     = &go_h;
  wa_h.log    = &log;
  wa_h.ev_id  = 2;

  wa_p1.ready = &ready;
  wa_p1.go    = &go_p1;
  wa_p1.log   = &log;
  wa_p1.ev_id = 4;

  ret = spawn_fifo_cpu0(&th_h, SCHED_PRIO_HIGHER, wait_and_log, &wa_h);
  if (ret != 0)
    {
      ptc_detail("pp spawn h ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_p1, SCHED_PRIO_LOW, wait_and_log, &wa_p1);
  if (ret != 0)
    {
      sem_post(&go_h);
      pthread_join(th_h, NULL);
      ptc_detail("pp spawn p1 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_p1);
      pthread_join(th_h, NULL);
      pthread_join(th_p1, NULL);
      ptc_detail("pp drain ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  pa.mtx         = &mtx;
  pa.go_h        = &go_h;
  pa.go_p1       = &go_p1;
  pa.log         = &log;
  pa.target_prio = SCHED_PRIO_LOW;
  pa.err         = 0;

  ret = spawn_fifo_cpu0(&th_a, SCHED_PRIO_BASE, pp_setprio_worker, &pa);
  if (ret != 0)
    {
      sem_post(&go_h);
      sem_post(&go_p1);
      pthread_join(th_h, NULL);
      pthread_join(th_p1, NULL);
      ptc_detail("pp spawn a ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  pthread_join(th_a, NULL);
  pthread_join(th_h, NULL);
  pthread_join(th_p1, NULL);

  pthread_mutex_destroy(&mtx);
  sem_destroy(&ready);
  sem_destroy(&go_h);
  sem_destroy(&go_p1);

  if (pa.err != 0)
    {
      ptc_detail("pp setschedprio err=%d iter=%d", pa.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 4))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("pp_lower order=%s want=[1,2,3,4] iter=%d", got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&mtx);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_h);
  sem_destroy(&go_p1);
  return 1;
}
#endif

#ifdef CONFIG_PRIORITY_INHERITANCE
static int run_pi_lower_case(int iter)
{
  static const int want[5] =
  {
    1, 2, 3, 4, 5
  };

  pthread_mutexattr_t mattr;
  pthread_mutex_t mtx;
  sem_t ready;
  sem_t go_w;
  sem_t go_h;
  sem_t go_p1;
  struct ev_log log;
  struct pi_waiter_arg wa_w;
  struct wait_log_arg wa_h;
  struct wait_log_arg wa_p1;
  struct pi_setprio_arg pa;
  pthread_t th_a;
  pthread_t th_w;
  pthread_t th_h;
  pthread_t th_p1;
  int ret;

  ev_init(&log);
  sem_init(&ready, 0, 0);
  sem_init(&go_w, 0, 0);
  sem_init(&go_h, 0, 0);
  sem_init(&go_p1, 0, 0);

  pthread_mutexattr_init(&mattr);
  pthread_mutexattr_setprotocol(&mattr, PTHREAD_PRIO_INHERIT);
  ret = pthread_mutex_init(&mtx, &mattr);
  pthread_mutexattr_destroy(&mattr);
  if (ret != 0)
    {
      ptc_detail("pi mutex_init ret=%d iter=%d", ret, iter);
      goto fail_sems;
    }

  wa_w.ready  = &ready;
  wa_w.go     = &go_w;
  wa_w.mtx    = &mtx;
  wa_w.log    = &log;
  wa_w.ev_id  = 2;
  wa_w.err    = 0;

  wa_h.ready  = &ready;
  wa_h.go     = &go_h;
  wa_h.log    = &log;
  wa_h.ev_id  = 3;

  wa_p1.ready = &ready;
  wa_p1.go    = &go_p1;
  wa_p1.log   = &log;
  wa_p1.ev_id = 5;

  ret = spawn_fifo_cpu0(&th_w, SCHED_PRIO_CEIL, pi_waiter_worker, &wa_w);
  if (ret != 0)
    {
      ptc_detail("pi spawn w ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_h, SCHED_PRIO_HIGHER, wait_and_log, &wa_h);
  if (ret != 0)
    {
      sem_post(&go_w);
      pthread_join(th_w, NULL);
      ptc_detail("pi spawn h ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  ret = spawn_fifo_cpu0(&th_p1, SCHED_PRIO_LOW, wait_and_log, &wa_p1);
  if (ret != 0)
    {
      sem_post(&go_w);
      sem_post(&go_h);
      pthread_join(th_w, NULL);
      pthread_join(th_h, NULL);
      ptc_detail("pi spawn p1 ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  sem_wait(&ready);
  sem_wait(&ready);
  sem_wait(&ready);
  ret = drain_cpu0();
  if (ret != 0)
    {
      sem_post(&go_w);
      sem_post(&go_h);
      sem_post(&go_p1);
      pthread_join(th_w, NULL);
      pthread_join(th_h, NULL);
      pthread_join(th_p1, NULL);
      ptc_detail("pi drain ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  pa.mtx         = &mtx;
  pa.go_w        = &go_w;
  pa.go_h        = &go_h;
  pa.go_p1       = &go_p1;
  pa.log         = &log;
  pa.target_prio = SCHED_PRIO_LOW;
  pa.err         = 0;

  ret = spawn_fifo_cpu0(&th_a, SCHED_PRIO_BASE, pi_setprio_worker, &pa);
  if (ret != 0)
    {
      sem_post(&go_w);
      sem_post(&go_h);
      sem_post(&go_p1);
      pthread_join(th_w, NULL);
      pthread_join(th_h, NULL);
      pthread_join(th_p1, NULL);
      ptc_detail("pi spawn a ret=%d iter=%d", ret, iter);
      goto fail_mtx;
    }

  pthread_join(th_a, NULL);
  pthread_join(th_w, NULL);
  pthread_join(th_h, NULL);
  pthread_join(th_p1, NULL);

  pthread_mutex_destroy(&mtx);
  sem_destroy(&ready);
  sem_destroy(&go_w);
  sem_destroy(&go_h);
  sem_destroy(&go_p1);

  if (pa.err != 0)
    {
      ptc_detail("pi setschedprio err=%d iter=%d", pa.err, iter);
      return 1;
    }

  if (wa_w.err != 0)
    {
      ptc_detail("pi waiter err=%d iter=%d", wa_w.err, iter);
      return 1;
    }

  if (!ev_match(&log, want, 5))
    {
      char got[48];

      ev_fmt(&log, got, sizeof(got));
      ptc_detail("pi_lower order=%s want=[1,2,3,4,5] iter=%d", got, iter);
      return 1;
    }

  return 0;

fail_mtx:
  pthread_mutex_destroy(&mtx);
fail_sems:
  sem_destroy(&ready);
  sem_destroy(&go_w);
  sem_destroy(&go_h);
  sem_destroy(&go_p1);
  return 1;
}
#endif

/****************************************************************************
 * Public Functions
 * **************************************************************************
 */

/* POSIX XSH 2.8.4 (SCHED_FIFO): when pthread_setschedprio() lowers the
 * priority of a running or runnable thread, it becomes the head of the
 * thread list for its new priority.  When holding a PRIO_PROTECT ceiling
 * or PRIO_INHERIT boost, lowering base priority keeps effective priority
 * until unlock.
 */

int ptc_setschedprio_lower_head(int iterations)
{
  static const int want_rtr[3] =
  {
    1, 2, 3
  };

  int i;

  for (i = 0; i < iterations; i++)
    {
      if (run_rtr_case("rtr_lower", SCHED_PRIO_HIGH, SCHED_PRIO_MID,
                       SCHED_PRIO_MID, false, true, want_rtr, i) != 0)
        {
          return 1;
        }

      if (run_self_case("self_lower", SCHED_PRIO_HIGH,
                        SCHED_PRIO_MID, i) != 0)
        {
          return 1;
        }

#ifdef CONFIG_PRIORITY_PROTECT
      if (run_pp_lower_case(i) != 0)
        {
          return 1;
        }
#endif

#ifdef CONFIG_PRIORITY_INHERITANCE
      if (run_pi_lower_case(i) != 0)
        {
          return 1;
        }
#endif
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* POSIX XSH 2.8.4 (SCHED_FIFO): when pthread_setschedprio() raises the
 * priority of a runnable thread, it becomes the tail of the thread list
 * for its new priority.
 */

int ptc_setschedprio_raise_tail(int iterations)
{
  static const int want[3] =
  {
    2, 3, 1
  };

  int i;

  for (i = 0; i < iterations; i++)
    {
      if (run_rtr_case("rtr_raise", SCHED_PRIO_MID, SCHED_PRIO_HIGH,
                       SCHED_PRIO_HIGH, false, false, want, i) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* POSIX XSH 2.8.4 (SCHED_FIFO): when pthread_setschedprio() leaves a
 * running or runnable thread's priority unchanged, the thread does not
 * change position in the thread list.
 */

int ptc_setschedprio_unchanged(int iterations)
{
  static const int want_rtr[3] =
  {
    1, 2, 3
  };

  int i;

  for (i = 0; i < iterations; i++)
    {
      if (run_rtr_case("rtr_unchanged", SCHED_PRIO_MID, SCHED_PRIO_MID,
                       SCHED_PRIO_MID, false, true, want_rtr, i) != 0)
        {
          return 1;
        }

      if (run_self_case("self_unchanged", SCHED_PRIO_MID,
                        SCHED_PRIO_MID, i) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* POSIX XSH 2.8.4 (SCHED_FIFO): sched_setparam() places a modified
 * runnable thread at the tail of its new priority list (regression guard
 * ensuring pthread_setschedprio() does not alter sched_setparam()).
 */

int ptc_sched_setparam_tail(int iterations)
{
  static const int want[3] =
  {
    2, 3, 1
  };

  int i;

  for (i = 0; i < iterations; i++)
    {
      if (run_rtr_case("setparam_lower", SCHED_PRIO_HIGH, SCHED_PRIO_MID,
                       SCHED_PRIO_MID, true, true, want, i) != 0)
        {
          return 1;
        }

      if (run_rtr_case("setparam_same", SCHED_PRIO_MID, SCHED_PRIO_MID,
                       SCHED_PRIO_MID, true, true, want, i) != 0)
        {
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* Equal-priority ready peers keep their FIFO order across a scheduler
 * lock/unlock and another task's exit (probing UP peer-reordering).
 */

int ptc_peer_order_preserved(int iterations)
{
  static const int want[4] =
  {
    1, 2, 3, 4
  };

  int i;

  for (i = 0; i < iterations; i++)
    {
      struct peer_ctrl_arg a;
      pthread_t ctrl;
      int ret;

      /* Sub-phase A: higher-priority task locks/unlocks and exits. */

      memset(&a, 0, sizeof(a));
      a.exiter_prio = SCHED_PRIO_HIGH;
      a.do_setparam = true;
      ev_init(&a.log);

      ret = spawn_fifo_cpu0(&ctrl, SCHED_PRIO_CTRL, peer_ctrl_worker, &a);
      if (ret != 0)
        {
          ptc_detail("peer_hi spawn ret=%d iter=%d", ret, i);
          return 1;
        }

      pthread_join(ctrl, NULL);
      if (a.err != 0)
        {
          ptc_detail("peer_hi err=%d iter=%d", a.err, i);
          return 1;
        }

      if (!ev_match(&a.log, want, 4))
        {
          char got[48];

          ev_fmt(&a.log, got, sizeof(got));
          ptc_detail("peer_hi order=%s want=[1,2,3,4] iter=%d", got, i);
          return 1;
        }

      /* Sub-phase B: equal-priority task ahead of peers locks/unlocks
       * via mutex and exits.
       */

      memset(&a, 0, sizeof(a));
      a.exiter_prio = SCHED_PRIO_MID;
      a.do_setparam = false;
      ev_init(&a.log);

      ret = spawn_fifo_cpu0(&ctrl, SCHED_PRIO_CTRL, peer_ctrl_worker, &a);
      if (ret != 0)
        {
          ptc_detail("peer_eq spawn ret=%d iter=%d", ret, i);
          return 1;
        }

      pthread_join(ctrl, NULL);
      if (a.err != 0)
        {
          ptc_detail("peer_eq err=%d iter=%d", a.err, i);
          return 1;
        }

      if (!ev_match(&a.log, want, 4))
        {
          char got[48];

          ev_fmt(&a.log, got, sizeof(got));
          ptc_detail("peer_eq order=%s want=[1,2,3,4] iter=%d", got, i);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}
