/****************************************************************************
 * apps/testing/sched/pthread_conformance/case_protect.c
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
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ptc.h"

#ifdef CONFIG_PRIORITY_PROTECT

/****************************************************************************
 * Pre-processor Definitions
 * **************************************************************************
 */

/* All worker threads run below main/watchdog (default 100) so the watchdog
 * can always preempt a stalled test even on UP.  All competing threads in
 * each case are pinned to CPU 0 under CONFIG_SMP with SCHED_FIFO so
 * priority-based preemption and FIFO queue order are deterministic.
 */

#define PRIO_LOW      50
#define PRIO_BASE     55
#define PRIO_MED      60
#define PRIO_MID_LOW  65
#define PRIO_C1       70
#define PRIO_MID_12   75
#define PRIO_C2_M1    79
#define PRIO_C2       80
#define PRIO_ABOVE    85

#define EV_MAX        16

/****************************************************************************
 * Private Types
 * **************************************************************************
 */

struct ev_log
{
  atomic_int count;
  int        ev[EV_MAX];
};

struct helper_arg
{
  sem_t         *go;
  struct ev_log *log;
  int            ev_id;
};

/****************************************************************************
 * Private Data
 * **************************************************************************
 */

static volatile sig_atomic_t g_pp_sig_hits;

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

static void pin_cpu0(void)
{
#ifdef CONFIG_SMP
  cpu_set_t set;

  CPU_ZERO(&set);
  CPU_SET(0, &set);
  pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#endif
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

static int init_pp_mutex(pthread_mutex_t *mtx, int ceiling, bool robust)
{
  pthread_mutexattr_t attr;
  int ret;

  pthread_mutexattr_init(&attr);
  ret = pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_PROTECT);
  if (ret == 0)
    {
      ret = pthread_mutexattr_setprioceiling(&attr, ceiling);
    }

#if !defined(CONFIG_PTHREAD_MUTEX_UNSAFE)
  if (ret == 0 && robust)
    {
      ret = pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST);
    }
#else
  (void)robust;
#endif

  if (ret == 0)
    {
      ret = pthread_mutex_init(mtx, &attr);
    }

  pthread_mutexattr_destroy(&attr);
  return ret;
}

static void add_ms(struct timespec *ts, long ms)
{
  ts->tv_sec  += ms / 1000;
  ts->tv_nsec += (ms % 1000) * 1000000L;
  if (ts->tv_nsec >= 1000000000L)
    {
      ts->tv_sec++;
      ts->tv_nsec -= 1000000000L;
    }
}

static void *helper_thread(void *arg)
{
  struct helper_arg *h = (struct helper_arg *)arg;

  pin_cpu0();
  while (sem_wait(h->go) != 0 && errno == EINTR)
    {
    }

  ev_push(h->log, h->ev_id);
  return NULL;
}

/* ---------- Case 1: protect_uncontended ---------- */

struct uncont_state
{
  pthread_mutex_t mtx;
  sem_t           go_b;
  struct ev_log   log;
  int             err;
};

static void *uncont_a(void *arg)
{
  struct uncont_state *st = (struct uncont_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_b);
      return NULL;
    }

  /* Make B (prio C-1) ready on CPU 0; A is at C so B must not preempt. */

  sem_post(&st->go_b);
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);

  /* On unlock A drops to PRIO_LOW; B (C-1) must preempt before ev 3. */

  ev_push(&st->log, 3);
  return NULL;
}

int ptc_protect_uncontended(int iterations)
{
  static const int want[] =
    {
      1, 2, 3
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct uncont_state st;
      struct helper_arg hb;
      pthread_t ta;
      pthread_t tb;
      int ret;

      ret = init_pp_mutex(&st.mtx, PRIO_C2, false);
      if (ret != 0)
        {
          ptc_detail("init_pp_mutex ret=%d", ret);
          return 1;
        }

      sem_init(&st.go_b, 0, 0);
      ev_init(&st.log);
      st.err = 0;

      hb.go = &st.go_b;
      hb.log = &st.log;
      hb.ev_id = 2;

      spawn_fifo_cpu0(&tb, PRIO_C2_M1, helper_thread, &hb);
      usleep(10000);
      spawn_fifo_cpu0(&ta, PRIO_LOW, uncont_a, &st);

      pthread_join(ta, NULL);
      pthread_join(tb, NULL);
      sem_destroy(&st.go_b);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0)
        {
          ptc_detail("lock err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 3))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 2: protect_contended_boost ---------- */

struct cont_state
{
  pthread_mutex_t mtx;
  sem_t           l_holding;
  sem_t           go_h;
  struct ev_log   log;
  int             l_err;
  int             m_err;
};

static void *cont_low(void *arg)
{
  struct cont_state *st = (struct cont_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->l_err = ret;
      sem_post(&st->l_holding);
      return NULL;
    }

  sem_post(&st->l_holding);

  /* Sleep while holding so M (PRIO_MED) can run on CPU 0 and block on mtx.
   */

  usleep(30000);
  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

static void *cont_med(void *arg)
{
  struct cont_state *st = (struct cont_state *)arg;
  int ret;

  pin_cpu0();
  while (sem_wait(&st->l_holding) != 0 && errno == EINTR)
    {
    }

  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->m_err = ret;
      sem_post(&st->go_h);
      return NULL;
    }

  /* On handoff, M must be boosted to C2; H (C2-1) must not preempt. */

  sem_post(&st->go_h);
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);

  /* On unlock M drops to PRIO_MED; H (C2-1) preempts before ev 3. */

  ev_push(&st->log, 3);
  return NULL;
}

int ptc_protect_contended_boost(int iterations)
{
  static const int want[] =
    {
      1, 2, 3
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct cont_state st;
      struct helper_arg hh;
      pthread_t tl;
      pthread_t tm;
      pthread_t th;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.l_holding, 0, 0);
      sem_init(&st.go_h, 0, 0);
      ev_init(&st.log);
      st.l_err = 0;
      st.m_err = 0;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 2;

      spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      spawn_fifo_cpu0(&tm, PRIO_MED, cont_med, &st);
      usleep(10000);
      spawn_fifo_cpu0(&tl, PRIO_LOW, cont_low, &st);

      pthread_join(tl, NULL);
      pthread_join(tm, NULL);
      pthread_join(th, NULL);
      sem_destroy(&st.l_holding);
      sem_destroy(&st.go_h);
      pthread_mutex_destroy(&st.mtx);

      if (st.l_err != 0 || st.m_err != 0)
        {
          ptc_detail("err l=%d m=%d iter=%d", st.l_err, st.m_err, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 3))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 3: protect_violation ---------- */

struct viol_state
{
  pthread_mutex_t m1; /* ceiling PRIO_C1 */
  pthread_mutex_t m2; /* ceiling PRIO_C2 */
  sem_t           held;
  sem_t           release;
  int             r_uncont_lock;
  int             r_uncont_try;
  int             r_cont_lock;
  int             r_nested_uncont;
  int             r_nested_try;
  int             r_nested_cont;
};

static void *viol_holder(void *arg)
{
  struct viol_state *st = (struct viol_state *)arg;

  pin_cpu0();
  pthread_mutex_lock(&st->m1);
  sem_post(&st->held);
  while (sem_wait(&st->release) != 0 && errno == EINTR)
    {
    }

  pthread_mutex_unlock(&st->m1);
  return NULL;
}

static void *viol_high(void *arg)
{
  struct viol_state *st = (struct viol_state *)arg;

  pin_cpu0();

  /* Subtest A: uncontended base > C1 */

  st->r_uncont_lock = pthread_mutex_lock(&st->m1);
  if (st->r_uncont_lock == 0)
    {
      pthread_mutex_unlock(&st->m1);
    }

  st->r_uncont_try = pthread_mutex_trylock(&st->m1);
  if (st->r_uncont_try == 0)
    {
      pthread_mutex_unlock(&st->m1);
    }

  return NULL;
}

static void *viol_high_cont(void *arg)
{
  struct viol_state *st = (struct viol_state *)arg;

  pin_cpu0();

  /* Subtest B: contended base > C1 must return EINVAL without blocking */

  st->r_cont_lock = pthread_mutex_lock(&st->m1);
  if (st->r_cont_lock == 0)
    {
      pthread_mutex_unlock(&st->m1);
    }

  return NULL;
}

static void *viol_nested_uncont(void *arg)
{
  struct viol_state *st = (struct viol_state *)arg;

  pin_cpu0();

  /* Subtest C: active-priority rule (Ada D.3(13)) — base <= C1 < C2,
   * hold M2 (active=C2), then lock M1 (C1 < C2) -> EINVAL.
   */

  if (pthread_mutex_lock(&st->m2) == 0)
    {
      st->r_nested_uncont = pthread_mutex_lock(&st->m1);
      if (st->r_nested_uncont == 0)
        {
          pthread_mutex_unlock(&st->m1);
        }

      st->r_nested_try = pthread_mutex_trylock(&st->m1);
      if (st->r_nested_try == 0)
        {
          pthread_mutex_unlock(&st->m1);
        }

      pthread_mutex_unlock(&st->m2);
    }

  return NULL;
}

static void *viol_nested_cont(void *arg)
{
  struct viol_state *st = (struct viol_state *)arg;

  pin_cpu0();

  /* Subtest D: contended active-priority violation -> EINVAL immediately */

  if (pthread_mutex_lock(&st->m2) == 0)
    {
      st->r_nested_cont = pthread_mutex_lock(&st->m1);
      if (st->r_nested_cont == 0)
        {
          pthread_mutex_unlock(&st->m1);
        }

      pthread_mutex_unlock(&st->m2);
    }

  return NULL;
}

int ptc_protect_violation(int iterations)
{
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct viol_state st;
      pthread_t t_hold;
      pthread_t t_w;

      memset(&st, 0, sizeof(st));
      st.r_uncont_lock = -1;
      st.r_uncont_try = -1;
      st.r_cont_lock = -1;
      st.r_nested_uncont = -1;
      st.r_nested_try = -1;
      st.r_nested_cont = -1;

      init_pp_mutex(&st.m1, PRIO_C1, false);
      init_pp_mutex(&st.m2, PRIO_C2, false);
      sem_init(&st.held, 0, 0);
      sem_init(&st.release, 0, 0);

      /* Subtest A */

      spawn_fifo_cpu0(&t_w, PRIO_MID_12, viol_high, &st);
      pthread_join(t_w, NULL);

      /* Subtest C */

      spawn_fifo_cpu0(&t_w, PRIO_LOW, viol_nested_uncont, &st);
      pthread_join(t_w, NULL);

      /* Subtest B: hold M1, test contended high locker */

      spawn_fifo_cpu0(&t_hold, PRIO_LOW, viol_holder, &st);
      while (sem_wait(&st.held) != 0 && errno == EINTR)
        {
        }

      spawn_fifo_cpu0(&t_w, PRIO_MID_12, viol_high_cont, &st);
      usleep(30000);
      sem_post(&st.release);
      pthread_join(t_w, NULL);
      pthread_join(t_hold, NULL);

      /* Subtest D: hold M1, test contended nested C2->C1 locker */

      spawn_fifo_cpu0(&t_hold, PRIO_LOW, viol_holder, &st);
      while (sem_wait(&st.held) != 0 && errno == EINTR)
        {
        }

      spawn_fifo_cpu0(&t_w, PRIO_LOW, viol_nested_cont, &st);
      usleep(30000);
      sem_post(&st.release);
      pthread_join(t_w, NULL);
      pthread_join(t_hold, NULL);

      sem_destroy(&st.held);
      sem_destroy(&st.release);
      pthread_mutex_destroy(&st.m1);
      pthread_mutex_destroy(&st.m2);

      if (st.r_uncont_lock != EINVAL || st.r_uncont_try != EINVAL ||
          st.r_cont_lock != EINVAL || st.r_nested_uncont != EINVAL ||
          st.r_nested_try != EINVAL || st.r_nested_cont != EINVAL)
        {
          ptc_detail("uncont=%d/%d cont=%d nest=%d/%d nest_cont=%d (want "
              "%d)",
                     st.r_uncont_lock, st.r_uncont_try, st.r_cont_lock,
                     st.r_nested_uncont, st.r_nested_try, st.r_nested_cont,
                     EINVAL);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 4 & 5: protect_nested / protect_nested_out_of_order ------
 */

struct nest_state
{
  pthread_mutex_t m1; /* ceiling PRIO_C1 */
  pthread_mutex_t m2; /* ceiling PRIO_C2 */
  sem_t           go_mid;
  sem_t           go_low;
  struct ev_log   log;
  bool            out_of_order;
  int             err;
};

static void *nest_worker(void *arg)
{
  struct nest_state *st = (struct nest_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->m1);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_mid);
      sem_post(&st->go_low);
      return NULL;
    }

  ret = pthread_mutex_lock(&st->m2);
  if (ret != 0)
    {
      st->err = ret;
      pthread_mutex_unlock(&st->m1);
      sem_post(&st->go_mid);
      sem_post(&st->go_low);
      return NULL;
    }

  /* Holding both M1 (C1=70) and M2 (C2=80); active = 80. */

  sem_post(&st->go_mid); /* PRIO_MID_12 = 75 */
  sem_post(&st->go_low); /* PRIO_MID_LOW = 65 */
  ev_push(&st->log, 1);

  if (!st->out_of_order)
    {
      /* LIFO: unlock M2 -> active drops to 70 -> mid(75) runs, low(65) waits
       */

      pthread_mutex_unlock(&st->m2);
      ev_push(&st->log, 3);

      /* Unlock M1 -> active drops to 50 -> low(65) runs */

      pthread_mutex_unlock(&st->m1);
      ev_push(&st->log, 5);
    }
  else
    {
      /* Out-of-order: unlock M1 first -> still holds M2(80), mid(75) waits
       */

      pthread_mutex_unlock(&st->m1);
      ev_push(&st->log, 2);

      /* Unlock M2 -> active drops to 50 -> mid(75) then low(65) run */

      pthread_mutex_unlock(&st->m2);
      ev_push(&st->log, 5);
    }

  return NULL;
}

static int run_nested(int iterations, bool out_of_order)
{
  static const int want_lifo[] =
    {
      1, 2, 3, 4, 5
    };

  static const int want_ooo[] =
    {
      1, 2, 3, 4, 5
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct nest_state st;
      struct helper_arg hmid;
      struct helper_arg hlow;
      pthread_t tw;
      pthread_t tmid;
      pthread_t tlow;

      init_pp_mutex(&st.m1, PRIO_C1, false);
      init_pp_mutex(&st.m2, PRIO_C2, false);
      sem_init(&st.go_mid, 0, 0);
      sem_init(&st.go_low, 0, 0);
      ev_init(&st.log);
      st.out_of_order = out_of_order;
      st.err = 0;

      hmid.go = &st.go_mid;
      hmid.log = &st.log;
      hmid.ev_id = out_of_order ? 3 : 2;

      hlow.go = &st.go_low;
      hlow.log = &st.log;
      hlow.ev_id = 4;

      spawn_fifo_cpu0(&tmid, PRIO_MID_12, helper_thread, &hmid);
      spawn_fifo_cpu0(&tlow, PRIO_MID_LOW, helper_thread, &hlow);
      usleep(10000);
      spawn_fifo_cpu0(&tw, PRIO_LOW, nest_worker, &st);

      pthread_join(tw, NULL);
      pthread_join(tmid, NULL);
      pthread_join(tlow, NULL);
      sem_destroy(&st.go_mid);
      sem_destroy(&st.go_low);
      pthread_mutex_destroy(&st.m1);
      pthread_mutex_destroy(&st.m2);

      if (st.err != 0)
        {
          ptc_detail("lock err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (!ev_match(&st.log, out_of_order ? want_ooo : want_lifo, 5))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3,4,5] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

int ptc_protect_nested(int iterations)
{
  return run_nested(iterations, false);
}

int ptc_protect_nested_out_of_order(int iterations)
{
  return run_nested(iterations, true);
}

/* ---------- Case 6: protect_unlock_no_tail ---------- */

struct notail_state
{
  pthread_mutex_t mtx;
  sem_t           go_p1;
  sem_t           go_p2;
  struct ev_log   log;
  int             err;
};

static void *notail_holder(void *arg)
{
  struct notail_state *st = (struct notail_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_p1);
      sem_post(&st->go_p2);
      return NULL;
    }

  /* Make two peers at same base prio (PRIO_MED) ready on CPU 0 in order. */

  sem_post(&st->go_p1);
  sem_post(&st->go_p2);

  /* Unlock drops priority from C2 back to PRIO_MED.  POSIX forbids moving
   * the unlocking thread to the tail of PRIO_MED (or reordering peers):
   * holder must log ev 1, then peer 1 logs ev 2, then peer 2 logs ev 3.
   */

  pthread_mutex_unlock(&st->mtx);
  ev_push(&st->log, 1);
  return NULL;
}

int ptc_protect_unlock_no_tail(int iterations)
{
  static const int want[] =
    {
      1, 2, 3
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct notail_state st;
      struct helper_arg hp1;
      struct helper_arg hp2;
      pthread_t th;
      pthread_t tp1;
      pthread_t tp2;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.go_p1, 0, 0);
      sem_init(&st.go_p2, 0, 0);
      ev_init(&st.log);
      st.err = 0;

      hp1.go = &st.go_p1;
      hp1.log = &st.log;
      hp1.ev_id = 2;

      hp2.go = &st.go_p2;
      hp2.log = &st.log;
      hp2.ev_id = 3;

      spawn_fifo_cpu0(&tp1, PRIO_MED, helper_thread, &hp1);
      spawn_fifo_cpu0(&tp2, PRIO_MED, helper_thread, &hp2);
      usleep(10000);
      spawn_fifo_cpu0(&th, PRIO_MED, notail_holder, &st);

      pthread_join(th, NULL);
      pthread_join(tp1, NULL);
      pthread_join(tp2, NULL);
      sem_destroy(&st.go_p1);
      sem_destroy(&st.go_p2);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0)
        {
          ptc_detail("lock err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 3))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 7 & 8: protect_condwait / protect_condtimedwait ----------
 */

struct cw_state
{
  pthread_mutex_t mtx;
  pthread_cond_t  cond;
  sem_t           go_h;
  sem_t           go_chk;
  int             ready;
  int             pred;
  bool            timed;
  bool            expect_timeout;
  bool            signal_under_lock;
  struct ev_log   log;
  int             err;
};

static void *cw_waiter(void *arg)
{
  struct cw_state *st = (struct cw_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_h);
      sem_post(&st->go_chk);
      return NULL;
    }

  st->ready = 1;
  if (st->timed && st->expect_timeout)
    {
      struct timespec ts;

      clock_gettime(CLOCK_REALTIME, &ts);
      add_ms(&ts, 40);
      ret = pthread_cond_timedwait(&st->cond, &st->mtx, &ts);
      if (ret != ETIMEDOUT)
        {
          st->err = ret == 0 ? -1 : ret;
        }
    }
  else
    {
      while (!st->pred)
        {
          if (st->timed)
            {
              struct timespec ts;

              clock_gettime(CLOCK_REALTIME, &ts);
              add_ms(&ts, 1000);
              ret = pthread_cond_timedwait(&st->cond, &st->mtx, &ts);
            }
          else
            {
              ret = pthread_cond_wait(&st->cond, &st->mtx);
            }

          if (ret != 0)
            {
              st->err = ret;
              break;
            }
        }
    }

  /* On return from cond_wait / cond_timedwait, waiter holds mtx and must
   * have ceiling C2 restored: Helper (C2-1) must not preempt before ev 2.
   */

  sem_post(&st->go_h);
  ev_push(&st->log, 2);

  pthread_mutex_unlock(&st->mtx);

  /* Helper (C2-1) preempts and logs ev 3; then waiter checks no boost leak
   * by waking chk (PRIO_BASE > PRIO_LOW) which must preempt before ev 5.
   */

  sem_post(&st->go_chk);
  ev_push(&st->log, 5);
  return NULL;
}

static void *cw_signaler(void *arg)
{
  struct cw_state *st = (struct cw_state *)arg;

  pin_cpu0();
  for (; ; )
    {
      int rdy;

      pthread_mutex_lock(&st->mtx);
      rdy = st->ready;
      if (rdy)
        {
          if (!st->expect_timeout)
            {
              st->pred = 1;
              if (st->signal_under_lock)
                {
                  /* Signal while holding mtx, then sleep briefly so waiter
                   * blocks on mtx and reacquires via contended handoff.
                   */

                  pthread_cond_signal(&st->cond);
                  ev_push(&st->log, 1);
                  usleep(15000);
                  pthread_mutex_unlock(&st->mtx);
                }
              else
                {
                  pthread_mutex_unlock(&st->mtx);

                  /* Signal after unlock: waiter is unboosted
                   * (PRIO_LOW < PRIO_MED), so signaler MUST continue and
                   * log ev 1 before waiter runs!
                   */

                  pthread_cond_signal(&st->cond);
                  ev_push(&st->log, 1);
                }

              return NULL;
            }
          else
            {
              pthread_mutex_unlock(&st->mtx);

              /* Waiter is blocked on timedwait with boost dropped; signaler
               * (PRIO_MED) runs and logs ev 1 before waiter's timeout fires.
               */

              ev_push(&st->log, 1);
              return NULL;
            }
        }

      pthread_mutex_unlock(&st->mtx);
      usleep(2000);
    }
}

static int run_condwait_case(int iterations, bool timed, bool expect_timeout,
                             bool signal_under_lock)
{
  static const int want[] =
    {
      1, 2, 3, 4, 5
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct cw_state st;
      struct helper_arg hh;
      struct helper_arg hc;
      pthread_t tw;
      pthread_t ts;
      pthread_t th;
      pthread_t tc;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      pthread_cond_init(&st.cond, NULL);
      sem_init(&st.go_h, 0, 0);
      sem_init(&st.go_chk, 0, 0);
      st.ready = 0;
      st.pred = 0;
      st.timed = timed;
      st.expect_timeout = expect_timeout;
      st.signal_under_lock = signal_under_lock;
      ev_init(&st.log);
      st.err = 0;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 3;

      hc.go = &st.go_chk;
      hc.log = &st.log;
      hc.ev_id = 4;

      spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      spawn_fifo_cpu0(&tc, PRIO_BASE, helper_thread, &hc);
      usleep(10000);
      spawn_fifo_cpu0(&tw, PRIO_LOW, cw_waiter, &st);
      spawn_fifo_cpu0(&ts, PRIO_MED, cw_signaler, &st);

      pthread_join(ts, NULL);
      pthread_join(tw, NULL);
      pthread_join(th, NULL);
      pthread_join(tc, NULL);
      sem_destroy(&st.go_h);
      sem_destroy(&st.go_chk);
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0)
        {
          ptc_detail("err=%d timed=%d to=%d iter=%d",
                     st.err, timed, expect_timeout, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 5))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3,4,5] timed=%d to=%d iter=%d",
                     buf, timed, expect_timeout, iter);
          return 1;
        }
    }

  return 0;
}

int ptc_protect_condwait(int iterations)
{
  if (run_condwait_case(iterations, false, false, false) != 0)
    {
      return 1;
    }

  if (run_condwait_case(iterations, false, false, true) != 0)
    {
      return 1;
    }

  ptc_detail("iterations=%d (uncont+cont)", iterations);
  return 0;
}

int ptc_protect_condtimedwait(int iterations)
{
  if (run_condwait_case(iterations, true, false, true) != 0)
    {
      return 1;
    }

  if (run_condwait_case(iterations, true, true, false) != 0)
    {
      return 1;
    }

  ptc_detail("iterations=%d (signal+timeout)", iterations);
  return 0;
}

/* ---------- Case 9: protect_timedlock_timeout ---------- */

struct tl_state
{
  pthread_mutex_t mtx;
  sem_t           l_holding;
  sem_t           go_chk_w;
  sem_t           go_chk_l;
  struct ev_log   log_w;
  struct ev_log   log_l;
  int             w_ret;
};

static void *tl_owner(void *arg)
{
  struct tl_state *st = (struct tl_state *)arg;

  pin_cpu0();
  pthread_mutex_lock(&st->mtx);
  sem_post(&st->l_holding);
  usleep(60000);
  pthread_mutex_unlock(&st->mtx);

  /* Owner (PRIO_LOW) must not keep boost: chk_l (PRIO_BASE) preempts. */

  sem_post(&st->go_chk_l);
  ev_push(&st->log_l, 2);
  return NULL;
}

static void *tl_waiter(void *arg)
{
  struct tl_state *st = (struct tl_state *)arg;
  struct timespec ts;

  pin_cpu0();
  while (sem_wait(&st->l_holding) != 0 && errno == EINTR)
    {
    }

  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 20);
  st->w_ret = pthread_mutex_timedlock(&st->mtx, &ts);
  if (st->w_ret == 0)
    {
      pthread_mutex_unlock(&st->mtx);
    }

  /* Waiter (PRIO_BASE) timed out and must not have boost: chk_w (PRIO_MED)
   * must preempt before ev 2.
   */

  sem_post(&st->go_chk_w);
  ev_push(&st->log_w, 2);
  return NULL;
}

int ptc_protect_timedlock_timeout(int iterations)
{
  static const int want[] =
    {
      1, 2
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct tl_state st;
      struct helper_arg hcw;
      struct helper_arg hcl;
      pthread_t to;
      pthread_t tw;
      pthread_t tcw;
      pthread_t tcl;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.l_holding, 0, 0);
      sem_init(&st.go_chk_w, 0, 0);
      sem_init(&st.go_chk_l, 0, 0);
      ev_init(&st.log_w);
      ev_init(&st.log_l);
      st.w_ret = -1;

      hcw.go = &st.go_chk_w;
      hcw.log = &st.log_w;
      hcw.ev_id = 1;

      hcl.go = &st.go_chk_l;
      hcl.log = &st.log_l;
      hcl.ev_id = 1;

      spawn_fifo_cpu0(&tcw, PRIO_MED, helper_thread, &hcw);
      spawn_fifo_cpu0(&tcl, PRIO_BASE, helper_thread, &hcl);
      spawn_fifo_cpu0(&tw, PRIO_BASE, tl_waiter, &st);
      usleep(10000);
      spawn_fifo_cpu0(&to, PRIO_LOW, tl_owner, &st);

      pthread_join(to, NULL);
      pthread_join(tw, NULL);
      pthread_join(tcw, NULL);
      pthread_join(tcl, NULL);
      sem_destroy(&st.l_holding);
      sem_destroy(&st.go_chk_w);
      sem_destroy(&st.go_chk_l);
      pthread_mutex_destroy(&st.mtx);

      if (st.w_ret != ETIMEDOUT)
        {
          ptc_detail("timedlock ret=%d want=%d iter=%d",
                     st.w_ret, ETIMEDOUT, iter);
          return 1;
        }

      if (!ev_match(&st.log_w, want, 2) || !ev_match(&st.log_l, want, 2))
        {
          char bw[32];
          char bl[32];

          ev_fmt(&st.log_w, bw, sizeof(bw));
          ev_fmt(&st.log_l, bl, sizeof(bl));
          ptc_detail("boost leak: w=%s l=%s want=[1,2] iter=%d", bw, bl,
              iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 10: protect_signal_blocked_locker ---------- */

static void pp_sig_handler(int signo)
{
  (void)signo;
  g_pp_sig_hits++;
}

struct sig_state
{
  pthread_mutex_t mtx;
  sem_t           l_holding;
  sem_t           go_h;
  sem_t           go_chk;
  struct ev_log   log;
  int             w_ret;
};

static void *sig_owner(void *arg)
{
  struct sig_state *st = (struct sig_state *)arg;

  pin_cpu0();
  pthread_mutex_lock(&st->mtx);
  sem_post(&st->l_holding);
  usleep(70000);
  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

static void *sig_waiter(void *arg)
{
  struct sig_state *st = (struct sig_state *)arg;

  pin_cpu0();
  while (sem_wait(&st->l_holding) != 0 && errno == EINTR)
    {
    }

  st->w_ret = pthread_mutex_lock(&st->mtx);
  if (st->w_ret != 0)
    {
      sem_post(&st->go_h);
      sem_post(&st->go_chk);
      return NULL;
    }

  /* Must have ceiling C2 on handoff: H (C2-1) must not preempt before ev 1
   */

  sem_post(&st->go_h);
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);

  /* H logs ev 2; now verify no boost leak via chk (PRIO_MED > PRIO_BASE) */

  sem_post(&st->go_chk);
  ev_push(&st->log, 4);
  return NULL;
}

int ptc_protect_signal_blocked_locker(int iterations)
{
  static const int want[] =
    {
      1, 2, 3, 4
    };

  struct sigaction sa;
  struct sigaction oldsa;
  int iter;

  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sa.sa_handler = pp_sig_handler;
  if (sigaction(SIGUSR1, &sa, &oldsa) != 0)
    {
      ptc_detail("sigaction errno=%d", errno);
      return 1;
    }

  g_pp_sig_hits = 0;

  for (iter = 0; iter < iterations; iter++)
    {
      struct sig_state st;
      struct helper_arg hh;
      struct helper_arg hc;
      pthread_t to;
      pthread_t tw;
      pthread_t th;
      pthread_t tc;
      sig_atomic_t before;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.l_holding, 0, 0);
      sem_init(&st.go_h, 0, 0);
      sem_init(&st.go_chk, 0, 0);
      ev_init(&st.log);
      st.w_ret = -1;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 2;

      hc.go = &st.go_chk;
      hc.log = &st.log;
      hc.ev_id = 3;

      spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      spawn_fifo_cpu0(&tc, PRIO_MED, helper_thread, &hc);
      spawn_fifo_cpu0(&tw, PRIO_BASE, sig_waiter, &st);
      usleep(10000);
      spawn_fifo_cpu0(&to, PRIO_LOW, sig_owner, &st);

      usleep(25000);
      before = g_pp_sig_hits;
      pthread_kill(tw, SIGUSR1);

      pthread_join(to, NULL);
      pthread_join(tw, NULL);
      pthread_join(th, NULL);
      pthread_join(tc, NULL);
      sem_destroy(&st.l_holding);
      sem_destroy(&st.go_h);
      sem_destroy(&st.go_chk);
      pthread_mutex_destroy(&st.mtx);

      if (st.w_ret != 0)
        {
          sigaction(SIGUSR1, &oldsa, NULL);
          ptc_detail("lock ret=%d (want 0) iter=%d", st.w_ret, iter);
          return 1;
        }

      if (g_pp_sig_hits == before)
        {
          sigaction(SIGUSR1, &oldsa, NULL);
          ptc_detail("signal handler did not run iter=%d", iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 4))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          sigaction(SIGUSR1, &oldsa, NULL);
          ptc_detail("order=%s want=[1,2,3,4] iter=%d", buf, iter);
          return 1;
        }
    }

  sigaction(SIGUSR1, &oldsa, NULL);
  ptc_detail("iterations=%d sig_hits=%d", iterations, (int)g_pp_sig_hits);
  return 0;
}

/* ---------- Case 11: protect_robust_owner_dead ---------- */

#if !defined(CONFIG_PTHREAD_MUTEX_UNSAFE)
struct rob_state
{
  pthread_mutex_t mtx;
  sem_t           o_holding;
  sem_t           go_chk1;
  sem_t           go_chk2;
  struct ev_log   log;
  int             w_ret;
  int             cons_ret;
  int             relock_ret;
};

static void *rob_owner(void *arg)
{
  struct rob_state *st = (struct rob_state *)arg;

  pin_cpu0();
  pthread_mutex_lock(&st->mtx);
  sem_post(&st->o_holding);
  usleep(30000);

  /* Exit without unlocking so robust mutex becomes EOWNERDEAD. */

  return NULL;
}

static void *rob_waiter(void *arg)
{
  struct rob_state *st = (struct rob_state *)arg;

  pin_cpu0();
  while (sem_wait(&st->o_holding) != 0 && errno == EINTR)
    {
    }

  st->w_ret = pthread_mutex_lock(&st->mtx);

  /* On NuttX, EOWNERDEAD resets the mutex (caller does not hold it).
   * Waiter (PRIO_BASE) must NOT have a leaked C2 boost: chk1 (PRIO_MED)
   * must preempt before ev 2.
   */

  sem_post(&st->go_chk1);
  ev_push(&st->log, 2);

  st->cons_ret = pthread_mutex_consistent(&st->mtx);
  st->relock_ret = pthread_mutex_lock(&st->mtx);
  if (st->relock_ret == 0)
    {
      pthread_mutex_unlock(&st->mtx);
    }

  /* After clean lock/unlock, chk2 (PRIO_MED) must preempt before ev 4. */

  sem_post(&st->go_chk2);
  ev_push(&st->log, 4);
  return NULL;
}

int ptc_protect_robust_owner_dead(int iterations)
{
  static const int want[] =
    {
      1, 2, 3, 4
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct rob_state st;
      struct helper_arg hc1;
      struct helper_arg hc2;
      pthread_t to;
      pthread_t tw;
      pthread_t tc1;
      pthread_t tc2;

      init_pp_mutex(&st.mtx, PRIO_C2, true);
      sem_init(&st.o_holding, 0, 0);
      sem_init(&st.go_chk1, 0, 0);
      sem_init(&st.go_chk2, 0, 0);
      ev_init(&st.log);
      st.w_ret = -1;
      st.cons_ret = -1;
      st.relock_ret = -1;

      hc1.go = &st.go_chk1;
      hc1.log = &st.log;
      hc1.ev_id = 1;

      hc2.go = &st.go_chk2;
      hc2.log = &st.log;
      hc2.ev_id = 3;

      spawn_fifo_cpu0(&tc1, PRIO_MED, helper_thread, &hc1);
      spawn_fifo_cpu0(&tc2, PRIO_MED, helper_thread, &hc2);
      spawn_fifo_cpu0(&tw, PRIO_BASE, rob_waiter, &st);
      usleep(10000);
      spawn_fifo_cpu0(&to, PRIO_LOW, rob_owner, &st);

      pthread_join(to, NULL);
      pthread_join(tw, NULL);
      pthread_join(tc1, NULL);
      pthread_join(tc2, NULL);
      sem_destroy(&st.o_holding);
      sem_destroy(&st.go_chk1);
      sem_destroy(&st.go_chk2);
      pthread_mutex_destroy(&st.mtx);

      if (st.w_ret != EOWNERDEAD || st.cons_ret != 0 || st.relock_ret != 0)
        {
          ptc_detail("w_ret=%d (want %d) cons=%d relock=%d iter=%d",
                     st.w_ret, EOWNERDEAD, st.cons_ret, st.relock_ret, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 4))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3,4] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}
#else
int ptc_protect_robust_owner_dead(int iterations)
{
  (void)iterations;
  ptc_detail("CONFIG_PTHREAD_MUTEX_UNSAFE enabled (robust mutex "
      "unavailable)");
  return PTC_RC_SKIP;
}
#endif

/* ---------- Case 12: protect_setparam_while_holding ---------- */

struct sp_state
{
  pthread_mutex_t mtx;
  sem_t           go_h;
  sem_t           go_chk;
  struct ev_log   log;
  int             err;
};

static void *sp_worker(void *arg)
{
  struct sp_state *st = (struct sp_state *)arg;
  struct sched_param sp;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_h);
      sem_post(&st->go_chk);
      return NULL;
    }

  /* Lower base priority from PRIO_MID_LOW (65) to PRIO_LOW (50) while
   * holding ceiling C2 (80).  Ceiling C2 must remain in force until unlock!
   */

  sp.sched_priority = PRIO_LOW;
  if (sched_setparam(0, &sp) != 0)
    {
      st->err = errno;
      pthread_mutex_unlock(&st->mtx);
      sem_post(&st->go_h);
      sem_post(&st->go_chk);
      return NULL;
    }

  sem_post(&st->go_h); /* PRIO_C2_M1 = 79 must NOT preempt */
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);

  /* H (79) runs ev 2.  Now worker must be at new base PRIO_LOW (50), NOT
   * old base 65, so chk (PRIO_BASE = 55) must preempt before ev 4.
   */

  sem_post(&st->go_chk);
  ev_push(&st->log, 4);
  return NULL;
}

int ptc_protect_setparam_while_holding(int iterations)
{
  static const int want[] =
    {
      1, 2, 3, 4
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct sp_state st;
      struct helper_arg hh;
      struct helper_arg hc;
      pthread_t tw;
      pthread_t th;
      pthread_t tc;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.go_h, 0, 0);
      sem_init(&st.go_chk, 0, 0);
      ev_init(&st.log);
      st.err = 0;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 2;

      hc.go = &st.go_chk;
      hc.log = &st.log;
      hc.ev_id = 3;

      spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      spawn_fifo_cpu0(&tc, PRIO_BASE, helper_thread, &hc);
      usleep(10000);
      spawn_fifo_cpu0(&tw, PRIO_MID_LOW, sp_worker, &st);

      pthread_join(tw, NULL);
      pthread_join(th, NULL);
      pthread_join(tc, NULL);
      sem_destroy(&st.go_h);
      sem_destroy(&st.go_chk);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0)
        {
          ptc_detail("err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (!ev_match(&st.log, want, 4))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("order=%s want=[1,2,3,4] iter=%d", buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 13: getschedparam_base ---------- */

struct gsp_state
{
  pthread_mutex_t mtx;
  int             prio_while_held;
  int             prio_after_setparam;
  int             prio_after_unlock;
  int             err;
};

static void *gsp_worker(void *arg)
{
  struct gsp_state *st = (struct gsp_state *)arg;
  struct sched_param sp;
  int policy;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      return NULL;
    }

  ret = pthread_getschedparam(pthread_self(), &policy, &sp);
  if (ret != 0)
    {
      st->err = ret;
      pthread_mutex_unlock(&st->mtx);
      return NULL;
    }

  st->prio_while_held = sp.sched_priority;

  /* Also verify base priority update via sched_setparam while boosted */

  sp.sched_priority = PRIO_LOW;
  if (sched_setparam(0, &sp) == 0 &&
      pthread_getschedparam(pthread_self(), &policy, &sp) == 0)
    {
      st->prio_after_setparam = sp.sched_priority;
    }

  pthread_mutex_unlock(&st->mtx);

  if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0)
    {
      st->prio_after_unlock = sp.sched_priority;
    }

  return NULL;
}

int ptc_getschedparam_base(int iterations)
{
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct gsp_state st;
      pthread_t tw;

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      st.prio_while_held = -1;
      st.prio_after_setparam = -1;
      st.prio_after_unlock = -1;
      st.err = 0;

      spawn_fifo_cpu0(&tw, PRIO_BASE, gsp_worker, &st);
      pthread_join(tw, NULL);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0)
        {
          ptc_detail("err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (st.prio_while_held != PRIO_BASE ||
          st.prio_after_setparam != PRIO_LOW ||
          st.prio_after_unlock != PRIO_LOW)
        {
          ptc_detail("held=%d (want %d) set=%d (want %d) unlk=%d (want %d)",
                     st.prio_while_held, PRIO_BASE,
                     st.prio_after_setparam, PRIO_LOW,
                     st.prio_after_unlock, PRIO_LOW);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 14: protect_timedlock_violation ---------- */

struct tviol_state
{
  pthread_mutex_t m_c1;
  pthread_mutex_t m_c2;
  sem_t           held;
  sem_t           release;
  int             uncont_ret;
  int             cont_ret;
  int             nest_uncont_ret;
  int             nest_cont_ret;
  int             err;
};

static void *tviol_holder(void *arg)
{
  struct tviol_state *st = (struct tviol_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->m_c1);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->held);
      return NULL;
    }

  sem_post(&st->held);
  while (sem_wait(&st->release) != 0 && errno == EINTR)
    {
    }

  pthread_mutex_unlock(&st->m_c1);
  return NULL;
}

static void *tviol_above(void *arg)
{
  struct tviol_state *st = (struct tviol_state *)arg;
  struct timespec ts;

  pin_cpu0();
  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 1000);

  if (st->uncont_ret == -1)
    {
      st->uncont_ret = pthread_mutex_timedlock(&st->m_c1, &ts);
      if (st->uncont_ret == 0)
        {
          pthread_mutex_unlock(&st->m_c1);
        }
    }
  else
    {
      st->cont_ret = pthread_mutex_timedlock(&st->m_c1, &ts);
      if (st->cont_ret == 0)
        {
          pthread_mutex_unlock(&st->m_c1);
        }
    }

  return NULL;
}

static void *tviol_nested(void *arg)
{
  struct tviol_state *st = (struct tviol_state *)arg;
  struct timespec ts;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->m_c2);
  if (ret != 0)
    {
      st->err = ret;
      return NULL;
    }

  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 1000);

  if (st->nest_uncont_ret == -1)
    {
      st->nest_uncont_ret = pthread_mutex_timedlock(&st->m_c1, &ts);
      if (st->nest_uncont_ret == 0)
        {
          pthread_mutex_unlock(&st->m_c1);
        }
    }
  else
    {
      st->nest_cont_ret = pthread_mutex_timedlock(&st->m_c1, &ts);
      if (st->nest_cont_ret == 0)
        {
          pthread_mutex_unlock(&st->m_c1);
        }
    }

  pthread_mutex_unlock(&st->m_c2);
  return NULL;
}

int ptc_protect_timedlock_violation(int iterations)
{
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct tviol_state st;
      pthread_t th;
      pthread_t tw;
      int ret;

      init_pp_mutex(&st.m_c1, PRIO_C1, false);
      init_pp_mutex(&st.m_c2, PRIO_C2, false);
      sem_init(&st.held, 0, 0);
      sem_init(&st.release, 0, 0);
      st.uncont_ret = -1;
      st.cont_ret = -1;
      st.nest_uncont_ret = -1;
      st.nest_cont_ret = -1;
      st.err = 0;

      /* 1. Uncontended base > C1 */

      ret = spawn_fifo_cpu0(&tw, PRIO_MID_12, tviol_above, &st);
      if (ret != 0)
        {
          ptc_detail("spawn uncont failed=%d", ret);
          return 1;
        }

      pthread_join(tw, NULL);

      /* 2. Uncontended nested active C2 > C1 */

      ret = spawn_fifo_cpu0(&tw, PRIO_LOW, tviol_nested, &st);
      if (ret != 0)
        {
          ptc_detail("spawn nest_uncont failed=%d", ret);
          return 1;
        }

      pthread_join(tw, NULL);

      /* 3 & 4. Contended base > C1 and contended nested active C2 > C1 */

      ret = spawn_fifo_cpu0(&th, PRIO_LOW, tviol_holder, &st);
      if (ret != 0)
        {
          ptc_detail("spawn holder failed=%d", ret);
          return 1;
        }

      while (sem_wait(&st.held) != 0 && errno == EINTR)
        {
        }

      ret = spawn_fifo_cpu0(&tw, PRIO_MID_12, tviol_above, &st);
      if (ret == 0)
        {
          pthread_join(tw, NULL);
        }

      ret = spawn_fifo_cpu0(&tw, PRIO_LOW, tviol_nested, &st);
      if (ret == 0)
        {
          pthread_join(tw, NULL);
        }

      sem_post(&st.release);
      pthread_join(th, NULL);

      sem_destroy(&st.held);
      sem_destroy(&st.release);
      pthread_mutex_destroy(&st.m_c1);
      pthread_mutex_destroy(&st.m_c2);

      if (st.err != 0)
        {
          ptc_detail("err=%d iter=%d", st.err, iter);
          return 1;
        }

      if (st.uncont_ret != EINVAL || st.cont_ret != EINVAL ||
          st.nest_uncont_ret != EINVAL || st.nest_cont_ret != EINVAL)
        {
          ptc_detail("uncont=%d cont=%d nest=%d nest_cont=%d (want %d)",
                     st.uncont_ret, st.cont_ret,
                     st.nest_uncont_ret, st.nest_cont_ret, EINVAL);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 15: protect_timedlock_boost ---------- */

struct tboost_state
{
  pthread_mutex_t mtx;
  sem_t           go_h;
  sem_t           l_locked;
  struct ev_log   log;
  int             err;
};

static void *tboost_uncont_worker(void *arg)
{
  struct tboost_state *st = (struct tboost_state *)arg;
  struct timespec ts;
  int ret;

  pin_cpu0();
  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 5000);

  ret = pthread_mutex_timedlock(&st->mtx, &ts);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_h);
      return NULL;
    }

  sem_post(&st->go_h); /* H at PRIO_C2_M1 must NOT preempt */
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);
  ev_push(&st->log, 3);
  return NULL;
}

static void *tboost_cont_l(void *arg)
{
  struct tboost_state *st = (struct tboost_state *)arg;
  int ret;

  pin_cpu0();
  ret = pthread_mutex_lock(&st->mtx);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->l_locked);
      return NULL;
    }

  sem_post(&st->l_locked);
  usleep(30000);
  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

static void *tboost_cont_m(void *arg)
{
  struct tboost_state *st = (struct tboost_state *)arg;
  struct timespec ts;
  int ret;

  pin_cpu0();
  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 5000);

  ret = pthread_mutex_timedlock(&st->mtx, &ts);
  if (ret != 0)
    {
      st->err = ret;
      sem_post(&st->go_h);
      return NULL;
    }

  /* Acquired via contended handoff: must be boosted to PRIO_C2 */

  sem_post(&st->go_h); /* H at PRIO_C2_M1 must NOT preempt */
  ev_push(&st->log, 1);

  pthread_mutex_unlock(&st->mtx);
  ev_push(&st->log, 3);
  return NULL;
}

int ptc_protect_timedlock_boost(int iterations)
{
  static const int want[] =
    {
      1, 2, 3
    };

  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct tboost_state st;
      struct helper_arg hh;
      pthread_t th;
      pthread_t tl;
      pthread_t tm;
      int ret;

      /* Sub-phase A: uncontended timedlock boost */

      init_pp_mutex(&st.mtx, PRIO_C2, false);
      sem_init(&st.go_h, 0, 0);
      sem_init(&st.l_locked, 0, 0);
      ev_init(&st.log);
      st.err = 0;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 2;

      ret = spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      if (ret != 0)
        {
          ptc_detail("spawn h(u) failed=%d", ret);
          return 1;
        }

      usleep(10000);
      ret = spawn_fifo_cpu0(&tm, PRIO_LOW, tboost_uncont_worker, &st);
      if (ret != 0)
        {
          sem_post(&st.go_h);
          pthread_join(th, NULL);
          ptc_detail("spawn w(u) failed=%d", ret);
          return 1;
        }

      pthread_join(tm, NULL);
      pthread_join(th, NULL);

      if (st.err != 0 || !ev_match(&st.log, want, 3))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          sem_destroy(&st.go_h);
          sem_destroy(&st.l_locked);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("uncont err=%d order=%s want=[1,2,3] iter=%d",
                     st.err, buf, iter);
          return 1;
        }

      /* Sub-phase B: contended timedlock handoff boost */

      ev_init(&st.log);
      st.err = 0;

      ret = spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      if (ret != 0)
        {
          ptc_detail("spawn h(c) failed=%d", ret);
          return 1;
        }

      ret = spawn_fifo_cpu0(&tl, PRIO_LOW, tboost_cont_l, &st);
      if (ret != 0)
        {
          sem_post(&st.go_h);
          pthread_join(th, NULL);
          ptc_detail("spawn l(c) failed=%d", ret);
          return 1;
        }

      while (sem_wait(&st.l_locked) != 0 && errno == EINTR)
        {
        }

      ret = spawn_fifo_cpu0(&tm, PRIO_MED, tboost_cont_m, &st);
      if (ret != 0)
        {
          pthread_join(tl, NULL);
          sem_post(&st.go_h);
          pthread_join(th, NULL);
          ptc_detail("spawn m(c) failed=%d", ret);
          return 1;
        }

      pthread_join(tl, NULL);
      pthread_join(tm, NULL);
      pthread_join(th, NULL);
      sem_destroy(&st.go_h);
      sem_destroy(&st.l_locked);
      pthread_mutex_destroy(&st.mtx);

      if (st.err != 0 || !ev_match(&st.log, want, 3))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("cont err=%d order=%s want=[1,2,3] iter=%d",
                     st.err, buf, iter);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

/* ---------- Case 16: protect_held_cap ---------- */

#ifdef CONFIG_SEM_PROTECT_MAX_HELD
#  define PTC_PROTECT_CAP CONFIG_SEM_PROTECT_MAX_HELD
#else
#  define PTC_PROTECT_CAP 16
#endif

struct cap_state
{
  pthread_mutex_t *mtx;
  int              cap;
  sem_t            go_h;
  struct ev_log    log;
  int              over_lock_ret;
  int              over_timed_ret;
  int              after_free_ret;
  int              err;
};

static void *cap_worker(void *arg)
{
  struct cap_state *st = (struct cap_state *)arg;
  struct timespec ts;
  int cap = st->cap;
  int i;
  int ret;

  pin_cpu0();

  /* Acquire cap distinct PRIO_PROTECT mutexes in non-decreasing ceiling
   * order: 0..cap-2 at PRIO_C1 (70), cap-1 at PRIO_C2 (80).
   */

  for (i = 0; i < cap; i++)
    {
      ret = pthread_mutex_lock(&st->mtx[i]);
      if (ret != 0)
        {
          st->err = ret;
          while (--i >= 0)
            {
              pthread_mutex_unlock(&st->mtx[i]);
            }

          sem_post(&st->go_h);
          return NULL;
        }
    }

  /* (cap + 1)th distinct mutex at PRIO_C2 must be refused with EAGAIN
   * without acquiring or corrupting tracked priority.
   */

  st->over_lock_ret = pthread_mutex_lock(&st->mtx[cap]);
  if (st->over_lock_ret == 0)
    {
      pthread_mutex_unlock(&st->mtx[cap]);
    }

  clock_gettime(CLOCK_REALTIME, &ts);
  add_ms(&ts, 1000);
  st->over_timed_ret = pthread_mutex_timedlock(&st->mtx[cap], &ts);
  if (st->over_timed_ret == 0)
    {
      pthread_mutex_unlock(&st->mtx[cap]);
    }

  /* H at PRIO_C2_M1 (79) must NOT preempt while m[cap-1] (80) is held */

  sem_post(&st->go_h);
  ev_push(&st->log, 1);

  /* Unlock m[0] (ceiling 70 if cap > 1, else skip to re-acquire check):
   * ceiling 80 remains in force if cap > 1, and a slot is freed so m[cap]
   * must now succeed.
   */

  if (cap > 1)
    {
      pthread_mutex_unlock(&st->mtx[0]);
      ev_push(&st->log, 2);

      st->after_free_ret = pthread_mutex_lock(&st->mtx[cap]);
      if (st->after_free_ret == 0)
        {
          pthread_mutex_unlock(&st->mtx[cap - 1]);
          ev_push(&st->log, 3);
          pthread_mutex_unlock(&st->mtx[cap]);
        }
      else
        {
          pthread_mutex_unlock(&st->mtx[cap - 1]);
          ev_push(&st->log, 3);
        }

      for (i = cap - 2; i >= 1; i--)
        {
          pthread_mutex_unlock(&st->mtx[i]);
        }
    }
  else
    {
      ev_push(&st->log, 2);
      ev_push(&st->log, 3);
      pthread_mutex_unlock(&st->mtx[0]);
      st->after_free_ret = pthread_mutex_lock(&st->mtx[cap]);
      if (st->after_free_ret == 0)
        {
          pthread_mutex_unlock(&st->mtx[cap]);
        }
    }

  /* All mutexes released: H (79) must have preempted (ev 4) before ev 5 */

  ev_push(&st->log, 5);
  return NULL;
}

int ptc_protect_held_cap(int iterations)
{
  static const int want[] =
    {
      1, 2, 3, 4, 5
    };

  const int cap = PTC_PROTECT_CAP;
  int iter;

  for (iter = 0; iter < iterations; iter++)
    {
      struct cap_state st;
      struct helper_arg hh;
      pthread_t th;
      pthread_t tw;
      int i;
      int ret;

      st.mtx = (pthread_mutex_t *)malloc((cap + 1) *
        sizeof(pthread_mutex_t));
      if (st.mtx == NULL)
        {
          ptc_detail("malloc failed cap=%d", cap);
          return 1;
        }

      for (i = 0; i <= cap; i++)
        {
          int ceil = (i >= cap - 1) ? PRIO_C2 : PRIO_C1;

          init_pp_mutex(&st.mtx[i], ceil, false);
        }

      st.cap = cap;
      sem_init(&st.go_h, 0, 0);
      ev_init(&st.log);
      st.over_lock_ret = -1;
      st.over_timed_ret = -1;
      st.after_free_ret = -1;
      st.err = 0;

      hh.go = &st.go_h;
      hh.log = &st.log;
      hh.ev_id = 4;

      ret = spawn_fifo_cpu0(&th, PRIO_C2_M1, helper_thread, &hh);
      if (ret != 0)
        {
          free(st.mtx);
          ptc_detail("spawn h failed=%d", ret);
          return 1;
        }

      usleep(10000);
      ret = spawn_fifo_cpu0(&tw, PRIO_LOW, cap_worker, &st);
      if (ret != 0)
        {
          sem_post(&st.go_h);
          pthread_join(th, NULL);
          free(st.mtx);
          ptc_detail("spawn w failed=%d", ret);
          return 1;
        }

      pthread_join(tw, NULL);
      pthread_join(th, NULL);
      sem_destroy(&st.go_h);
      for (i = 0; i <= cap; i++)
        {
          pthread_mutex_destroy(&st.mtx[i]);
        }

      free(st.mtx);

      if (st.err != 0)
        {
          ptc_detail("err=%d cap=%d iter=%d", st.err, cap, iter);
          return 1;
        }

      if (st.over_lock_ret != EAGAIN || st.over_timed_ret != EAGAIN ||
          st.after_free_ret != 0)
        {
          ptc_detail("cap=%d over_lock=%d over_timed=%d after_free=%d "
              "(want %d/%d/0)",
                     cap, st.over_lock_ret, st.over_timed_ret,
                     st.after_free_ret, EAGAIN, EAGAIN);
          return 1;
        }

      if (!ev_match(&st.log, want, 5))
        {
          char buf[64];

          ev_fmt(&st.log, buf, sizeof(buf));
          ptc_detail("cap=%d order=%s want=[1,2,3,4,5] iter=%d",
                     cap, buf, iter);
          return 1;
        }
    }

  ptc_detail("cap=%d iterations=%d", cap, iterations);
  return 0;
}

#else /* !CONFIG_PRIORITY_PROTECT */

#define PTC_PP_DISABLED(name) \
  int name(int iterations) \
  { \
    (void)iterations; \
    ptc_detail("CONFIG_PRIORITY_PROTECT not enabled"); \
    return PTC_RC_SKIP; \
  }

PTC_PP_DISABLED(ptc_protect_uncontended)
PTC_PP_DISABLED(ptc_protect_contended_boost)
PTC_PP_DISABLED(ptc_protect_violation)
PTC_PP_DISABLED(ptc_protect_nested)
PTC_PP_DISABLED(ptc_protect_nested_out_of_order)
PTC_PP_DISABLED(ptc_protect_unlock_no_tail)
PTC_PP_DISABLED(ptc_protect_condwait)
PTC_PP_DISABLED(ptc_protect_condtimedwait)
PTC_PP_DISABLED(ptc_protect_timedlock_timeout)
PTC_PP_DISABLED(ptc_protect_signal_blocked_locker)
PTC_PP_DISABLED(ptc_protect_robust_owner_dead)
PTC_PP_DISABLED(ptc_protect_setparam_while_holding)
PTC_PP_DISABLED(ptc_getschedparam_base)
PTC_PP_DISABLED(ptc_protect_timedlock_violation)
PTC_PP_DISABLED(ptc_protect_timedlock_boost)
PTC_PP_DISABLED(ptc_protect_held_cap)

#endif /* CONFIG_PRIORITY_PROTECT */
