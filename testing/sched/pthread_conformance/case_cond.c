/****************************************************************************
 * apps/testing/sched/pthread_conformance/case_cond.c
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
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "ptc.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define COND_RING_SLOTS     8
#define COND_STALL_MS       2000
#define COND_NWAITERS       4
#define COND_BUDGET_MS      ((uint64_t)PTC_BUDGET_SEC * 1000ULL)

/* Per-unit hazard rates from ESP32-S3 SMP QEMU unpatched measurements:
 * - cond_broadcast_race: 9/15 = 60% per 20000 items -> -ln(0.40)/20000
 * - cond_broadcast_all:  2/10 = 20% per 50 iters    -> -ln(0.80)/50
 */

#define COND_RACE_LAMBDA    4.58145365937e-5
#define COND_ALL_LAMBDA     4.46287102628e-3

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct cond_race_state
{
  pthread_mutex_t mtx;
  pthread_cond_t  cond;
  int             buf[COND_RING_SLOTS];
  int             head;
  int             tail;
  int             count;
  int             target;
  atomic_int      produced;
  atomic_int      consumed;
  atomic_int      abort_flag;
  int             mismatch;
  int             prod_err;
  int             cons_err;
};

struct cond_all_state
{
  pthread_mutex_t mtx;
  pthread_cond_t  cond;
  sem_t           fifth_sem;
  int             waiting_mask;
  int             go;
  int             fifth_stop;
  int             fifth_cpu;
  atomic_int      done_count;
  atomic_int      waiter_err;
};

struct cond_all_arg
{
  struct cond_all_state *st;
  int                    id;
};

struct cond_sig_state
{
  pthread_mutex_t mtx;
  pthread_cond_t  cond;
  int             ready;
  int             pred;
  int             wait_err;
  int             spurious_wakeups;
  atomic_int      exited;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile sig_atomic_t g_cond_sig_hits;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void ptc_pin_cpu(int cpu)
{
#ifdef CONFIG_SMP
  cpu_set_t set;

  CPU_ZERO(&set);
  CPU_SET(cpu % CPU_SETSIZE, &set);
  pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#else
  (void)cpu;
#endif
}

static uint64_t ptc_now_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static double ptc_exp_neg(double x)
{
  double term = 1.0;
  double sum = 1.0;
  int i;

  if (x <= 0.0)
    {
      return 1.0;
    }

  if (x > 20.0)
    {
      return 0.0;
    }

  for (i = 1; i < 40; i++)
    {
      term *= x / (double)i;
      sum += term;
      if (term < 1e-12)
        {
          break;
        }
    }

  return 1.0 / sum;
}

/* ---------- Case 1: cond_broadcast_race ---------- */

static void *cond_race_producer(void *arg)
{
  struct cond_race_state *st = (struct cond_race_state *)arg;
  int i;
  int ret;

  ptc_pin_cpu(0);

  for (i = 0; i < st->target; i++)
    {
      pthread_mutex_lock(&st->mtx);
      while (st->count == COND_RING_SLOTS && !atomic_load(&st->abort_flag))
        {
          ret = pthread_cond_wait(&st->cond, &st->mtx);
          if (ret != 0)
            {
              st->prod_err = ret;
              pthread_mutex_unlock(&st->mtx);
              return NULL;
            }
        }

      if (atomic_load(&st->abort_flag))
        {
          pthread_mutex_unlock(&st->mtx);
          return NULL;
        }

      st->buf[st->tail] = i;
      st->tail = (st->tail + 1) % COND_RING_SLOTS;
      st->count++;
      atomic_store(&st->produced, i + 1);
      pthread_cond_broadcast(&st->cond);
      pthread_mutex_unlock(&st->mtx);
    }

  return NULL;
}

static void *cond_race_consumer(void *arg)
{
  struct cond_race_state *st = (struct cond_race_state *)arg;
  int i;
  int val;
  int ret;

  ptc_pin_cpu(1);

  for (i = 0; i < st->target; i++)
    {
      pthread_mutex_lock(&st->mtx);
      while (st->count == 0 && !atomic_load(&st->abort_flag))
        {
          ret = pthread_cond_wait(&st->cond, &st->mtx);
          if (ret != 0)
            {
              st->cons_err = ret;
              pthread_mutex_unlock(&st->mtx);
              return NULL;
            }
        }

      if (atomic_load(&st->abort_flag))
        {
          pthread_mutex_unlock(&st->mtx);
          return NULL;
        }

      val = st->buf[st->head];
      st->head = (st->head + 1) % COND_RING_SLOTS;
      st->count--;
      if (val != i)
        {
          st->mismatch++;
        }

      atomic_store(&st->consumed, i + 1);
      pthread_cond_broadcast(&st->cond);
      pthread_mutex_unlock(&st->mtx);
    }

  return NULL;
}

int ptc_cond_broadcast_race(int iterations)
{
  struct cond_race_state st;
  pthread_t prod;
  pthread_t cons;
  int last_p = -1;
  int last_c = -1;
  uint64_t start_ms;
  uint64_t last_progress;
  bool stalled = false;
  bool budgeted = false;
  int p;
  int c;

  pthread_mutex_init(&st.mtx, NULL);
  pthread_cond_init(&st.cond, NULL);
  st.head = 0;
  st.tail = 0;
  st.count = 0;
  st.target = iterations;
  atomic_init(&st.produced, 0);
  atomic_init(&st.consumed, 0);
  atomic_init(&st.abort_flag, 0);
  st.mismatch = 0;
  st.prod_err = 0;
  st.cons_err = 0;

  if (pthread_create(&prod, NULL, cond_race_producer, &st) != 0)
    {
      ptc_detail("failed to create producer");
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);
      return 1;
    }

  if (pthread_create(&cons, NULL, cond_race_consumer, &st) != 0)
    {
      atomic_store(&st.abort_flag, 1);
      pthread_mutex_lock(&st.mtx);
      pthread_cond_broadcast(&st.cond);
      pthread_mutex_unlock(&st.mtx);
      pthread_join(prod, NULL);
      ptc_detail("failed to create consumer");
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);
      return 1;
    }

  start_ms = ptc_now_ms();
  last_progress = start_ms;
  for (; ; )
    {
      uint64_t now;

      p = atomic_load(&st.produced);
      c = atomic_load(&st.consumed);

      if (p >= iterations && c >= iterations)
        {
          break;
        }

      if (st.prod_err != 0 || st.cons_err != 0)
        {
          break;
        }

      now = ptc_now_ms();
      if (now - start_ms >= COND_BUDGET_MS)
        {
          budgeted = true;
          atomic_store(&st.abort_flag, 1);
          pthread_mutex_lock(&st.mtx);
          pthread_cond_broadcast(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          break;
        }

      if (p != last_p || c != last_c)
        {
          last_p = p;
          last_c = c;
          last_progress = now;
        }
      else if (now - last_progress >= COND_STALL_MS)
        {
          stalled = true;
          atomic_store(&st.abort_flag, 1);
          pthread_mutex_lock(&st.mtx);
          pthread_cond_broadcast(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          break;
        }

      usleep(1000);
    }

  pthread_join(prod, NULL);
  pthread_join(cons, NULL);
  pthread_cond_destroy(&st.cond);
  pthread_mutex_destroy(&st.mtx);

  if (stalled)
    {
      ptc_detail("lost wakeup stall after %dms: produced=%d consumed=%d/%d",
                 COND_STALL_MS, p, c, iterations);
      return 1;
    }

  if (st.prod_err != 0 || st.cons_err != 0)
    {
      ptc_detail("cond_wait error: prod=%d cons=%d",
                 st.prod_err, st.cons_err);
      return 1;
    }

  if (st.mismatch != 0)
    {
      ptc_detail("data mismatch=%d/%d", st.mismatch, iterations);
      return 1;
    }

  if (budgeted)
    {
      int reached = p < c ? p : c;
      int disc_x100 = (int)(10000.0 *
                            (1.0 - ptc_exp_neg(COND_RACE_LAMBDA *
                                               (double)reached)) + 0.5);

      ptc_detail("budget %ds reached at %d/%d items (disc=%d.%02d%%)",
                 PTC_BUDGET_SEC, reached, iterations,
                 disc_x100 / 100, disc_x100 % 100);
      return PTC_RC_SKIP;
    }

  ptc_detail("items=%d slots=%d", iterations, COND_RING_SLOTS);
  return 0;
}

/* ---------- Case 2: cond_broadcast_all ---------- */

static void *cond_all_waiter(void *arg)
{
  struct cond_all_arg *a = (struct cond_all_arg *)arg;
  struct cond_all_state *st = a->st;
  volatile int spin;
  int ret;

  ptc_pin_cpu(0);

  pthread_mutex_lock(&st->mtx);
  st->waiting_mask |= (1 << a->id);
  if (st->waiting_mask == ((1 << COND_NWAITERS) - 1))
    {
      /* Brief hold so broadcaster on the other CPU queues on mtx. */

      for (spin = 0; spin < 200; spin++)
        {
        }
    }

  while (!st->go)
    {
      ret = pthread_cond_wait(&st->cond, &st->mtx);
      if (ret != 0)
        {
          atomic_store(&st->waiter_err, ret);
          break;
        }
    }

  pthread_mutex_unlock(&st->mtx);
  atomic_fetch_add(&st->done_count, 1);
  return NULL;
}

static void *cond_all_fifth(void *arg)
{
  struct cond_all_state *st = (struct cond_all_state *)arg;
  int ret;

  ptc_pin_cpu(st->fifth_cpu);

  while (sem_wait(&st->fifth_sem) != 0 && errno == EINTR)
    {
    }

  pthread_mutex_lock(&st->mtx);
  while (!st->fifth_stop)
    {
      ret = pthread_cond_wait(&st->cond, &st->mtx);
      if (ret != 0)
        {
          atomic_store(&st->waiter_err, ret);
          break;
        }
    }

  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

int ptc_cond_broadcast_all(int iterations)
{
  struct sched_param sp;
  int policy;
  int base_prio;
  uint64_t start_ms;
  int iter;
  int w;

  ptc_pin_cpu(1);

  if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0)
    {
      base_prio = sp.sched_priority;
    }
  else
    {
      base_prio = 100;
    }

  start_ms = ptc_now_ms();
  for (iter = 0; iter < iterations; iter++)
    {
      if (iter > 0 && ptc_now_ms() - start_ms >= COND_BUDGET_MS)
        {
          int disc_x100 = (int)(10000.0 *
                                (1.0 - ptc_exp_neg(COND_ALL_LAMBDA *
                                                   (double)iter)) + 0.5);

          ptc_detail("budget %ds reached at %d/%d iters (disc=%d.%02d%%)",
                     PTC_BUDGET_SEC, iter, iterations,
                     disc_x100 / 100, disc_x100 % 100);
          return PTC_RC_SKIP;
        }

      struct cond_all_state st;
      struct cond_all_arg args[COND_NWAITERS];
      pthread_t waiters[COND_NWAITERS];
      pthread_t fifth;
      pthread_attr_t w_attr;
      pthread_attr_t f_attr;
      struct sched_param w_sp;
      struct sched_param f_sp;
      uint64_t deadline;
      bool stalled = false;
      int done;

      pthread_mutex_init(&st.mtx, NULL);
      pthread_cond_init(&st.cond, NULL);
      sem_init(&st.fifth_sem, 0, 0);
      st.waiting_mask = 0;
      st.go = 0;
      st.fifth_stop = 0;
      st.fifth_cpu = iter & 1;
      atomic_init(&st.done_count, 0);
      atomic_init(&st.waiter_err, 0);

      pthread_attr_init(&w_attr);
      w_sp.sched_priority = base_prio > 20 ? base_prio - 10 : base_prio;
      pthread_attr_setschedparam(&w_attr, &w_sp);
#ifdef CONFIG_SMP
      {
        cpu_set_t w_set;

        CPU_ZERO(&w_set);
        CPU_SET(0, &w_set);
        pthread_attr_setaffinity_np(&w_attr, sizeof(w_set), &w_set);
      }
#endif

      pthread_attr_init(&f_attr);
      f_sp.sched_priority = base_prio < 240 ? base_prio + 5 : base_prio;
      pthread_attr_setschedparam(&f_attr, &f_sp);
#ifdef CONFIG_SMP
      {
        cpu_set_t f_set;

        CPU_ZERO(&f_set);
        CPU_SET(st.fifth_cpu % CPU_SETSIZE, &f_set);
        pthread_attr_setaffinity_np(&f_attr, sizeof(f_set), &f_set);
      }
#endif

      for (w = 0; w < COND_NWAITERS; w++)
        {
          args[w].st = &st;
          args[w].id = w;
          if (pthread_create(&waiters[w], &w_attr, cond_all_waiter,
                             &args[w]) != 0)
            {
              int j;

              pthread_mutex_lock(&st.mtx);
              st.go = 1;
              pthread_cond_broadcast(&st.cond);
              pthread_mutex_unlock(&st.mtx);
              for (j = 0; j < w; j++)
                {
                  pthread_join(waiters[j], NULL);
                }

              pthread_attr_destroy(&w_attr);
              pthread_attr_destroy(&f_attr);
              pthread_cond_destroy(&st.cond);
              pthread_mutex_destroy(&st.mtx);
              ptc_detail("failed to create waiter %d at iter %d", w, iter);
              return 1;
            }
        }

      if (pthread_create(&fifth, &f_attr, cond_all_fifth, &st) != 0)
        {
          pthread_mutex_lock(&st.mtx);
          st.go = 1;
          pthread_cond_broadcast(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          for (w = 0; w < COND_NWAITERS; w++)
            {
              pthread_join(waiters[w], NULL);
            }

          pthread_attr_destroy(&w_attr);
          pthread_attr_destroy(&f_attr);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("failed to create fifth thread at iter %d", iter);
          return 1;
        }

      pthread_attr_destroy(&w_attr);
      pthread_attr_destroy(&f_attr);

      /* Wait until all four waiters have set their flag under the mutex. */

      deadline = ptc_now_ms() + COND_STALL_MS;
      for (; ; )
        {
          int mask;

          pthread_mutex_lock(&st.mtx);
          mask = st.waiting_mask;
          if (mask == ((1 << COND_NWAITERS) - 1))
            {
              /* Broadcaster holds mutex, sees all four flags, broadcasts;
               * release the fifth thread to start waiting immediately.
               */

              st.go = 1;
              pthread_cond_broadcast(&st.cond);
              sem_post(&st.fifth_sem);
              pthread_mutex_unlock(&st.mtx);
              break;
            }

          pthread_mutex_unlock(&st.mtx);
          if (ptc_now_ms() >= deadline)
            {
              printf("PTC cond_broadcast_all FAIL setup timeout "
                     "at iter %d/%d: waiting_mask=0x%x\n",
                     iter + 1, iterations, mask);
              fflush(stdout);
              _exit(1);
            }

#ifdef CONFIG_SMP
          sched_yield();
#else
          usleep(1000);
#endif
        }

      /* Wait for all four waiters to return. */

      deadline = ptc_now_ms() + COND_STALL_MS;
      while ((done = atomic_load(&st.done_count)) < COND_NWAITERS)
        {
          if (ptc_now_ms() >= deadline)
            {
              stalled = true;
              break;
            }

          usleep(1000);
        }

      /* Wake fifth thread (and rescue any stalled waiter for clean exit). */

      pthread_mutex_lock(&st.mtx);
      st.fifth_stop = 1;
      pthread_cond_broadcast(&st.cond);
      pthread_mutex_unlock(&st.mtx);

      if (stalled)
        {
          deadline = ptc_now_ms() + 500;
          while (atomic_load(&st.done_count) < COND_NWAITERS &&
                 ptc_now_ms() < deadline)
            {
              usleep(1000);
            }

          if (atomic_load(&st.done_count) < COND_NWAITERS)
            {
              printf("PTC cond_broadcast_all FAIL lost wakeup "
                     "at iter %d/%d: woke %d/%d "
                     "(unrescuable, fifth_cpu=%d)\n",
                     iter + 1, iterations, done, COND_NWAITERS,
                     st.fifth_cpu);
              fflush(stdout);
              _exit(1);
            }
        }

      for (w = 0; w < COND_NWAITERS; w++)
        {
          pthread_join(waiters[w], NULL);
        }

      pthread_join(fifth, NULL);
      sem_destroy(&st.fifth_sem);
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);

      if (stalled)
        {
          ptc_detail("lost wakeup at iter %d/%d: woke %d/%d waiters",
                     iter + 1, iterations, done, COND_NWAITERS);
          return 1;
        }

      if (atomic_load(&st.waiter_err) != 0)
        {
          ptc_detail("cond_wait error=%d at iter %d/%d",
                     atomic_load(&st.waiter_err), iter + 1, iterations);
          return 1;
        }
    }

  ptc_detail("iterations=%d waiters=%d", iterations, COND_NWAITERS);
  return 0;
}

/* ---------- Case 3: cond_wait_signal ---------- */

static void cond_sig_handler(int signo)
{
  (void)signo;
  g_cond_sig_hits++;
}

static void *cond_sig_waiter(void *arg)
{
  struct cond_sig_state *st = (struct cond_sig_state *)arg;
  int ret;

  ptc_pin_cpu(1);

  pthread_mutex_lock(&st->mtx);
  st->ready = 1;
  while (!st->pred)
    {
      ret = pthread_cond_wait(&st->cond, &st->mtx);
      if (ret != 0)
        {
          st->wait_err = ret;
          break;
        }

      if (!st->pred)
        {
          st->spurious_wakeups++;
        }
    }

  pthread_mutex_unlock(&st->mtx);
  atomic_store(&st->exited, 1);
  return NULL;
}

int ptc_cond_wait_signal(int iterations)
{
  struct sigaction sa;
  struct sigaction oldsa;
  int total_spurious = 0;
  int iter;

  ptc_pin_cpu(0);

  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sa.sa_handler = cond_sig_handler;
  if (sigaction(SIGUSR1, &sa, &oldsa) != 0)
    {
      ptc_detail("sigaction failed errno=%d", errno);
      return 1;
    }

  for (iter = 0; iter < iterations; iter++)
    {
      struct cond_sig_state st;
      pthread_t waiter;
      uint64_t deadline;
      sig_atomic_t before;
      int kret;

      pthread_mutex_init(&st.mtx, NULL);
      pthread_cond_init(&st.cond, NULL);
      st.ready = 0;
      st.pred = 0;
      st.wait_err = 0;
      st.spurious_wakeups = 0;
      atomic_init(&st.exited, 0);

      if (pthread_create(&waiter, NULL, cond_sig_waiter, &st) != 0)
        {
          sigaction(SIGUSR1, &oldsa, NULL);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("failed to create waiter at iter %d", iter);
          return 1;
        }

      /* Wait for waiter to hold mutex and enter pthread_cond_wait. */

      for (; ; )
        {
          int rdy;

          pthread_mutex_lock(&st.mtx);
          rdy = st.ready;
          pthread_mutex_unlock(&st.mtx);
          if (rdy)
            {
              break;
            }

          sched_yield();
        }

      usleep(10000);

      before = g_cond_sig_hits;
      kret = pthread_kill(waiter, SIGUSR1);
      if (kret != 0)
        {
          pthread_mutex_lock(&st.mtx);
          st.pred = 1;
          pthread_cond_signal(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          pthread_join(waiter, NULL);
          sigaction(SIGUSR1, &oldsa, NULL);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("pthread_kill failed ret=%d at iter %d", kret, iter);
          return 1;
        }

      /* Give the signal handler time to run while predicate is false. */

      deadline = ptc_now_ms() + 1000;
      while (g_cond_sig_hits == before && ptc_now_ms() < deadline)
        {
          usleep(1000);
        }

      if (g_cond_sig_hits == before)
        {
          pthread_mutex_lock(&st.mtx);
          st.pred = 1;
          pthread_cond_signal(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          pthread_join(waiter, NULL);
          sigaction(SIGUSR1, &oldsa, NULL);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("signal handler did not run at iter %d/%d",
                     iter + 1, iterations);
          return 1;
        }

      /* Waiter must not have exited with EINTR while pred is false. */

      usleep(10000);
      if (atomic_load(&st.exited))
        {
          pthread_join(waiter, NULL);
          sigaction(SIGUSR1, &oldsa, NULL);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("waiter exited early at iter %d/%d wait_err=%d",
                     iter + 1, iterations, st.wait_err);
          return 1;
        }

      /* Now make predicate true and signal. */

      pthread_mutex_lock(&st.mtx);
      st.pred = 1;
      pthread_cond_signal(&st.cond);
      pthread_mutex_unlock(&st.mtx);

      deadline = ptc_now_ms() + COND_STALL_MS;
      while (!atomic_load(&st.exited) && ptc_now_ms() < deadline)
        {
          usleep(1000);
        }

      if (!atomic_load(&st.exited))
        {
          pthread_mutex_lock(&st.mtx);
          pthread_cond_broadcast(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          pthread_join(waiter, NULL);
          sigaction(SIGUSR1, &oldsa, NULL);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("waiter did not wake after signal at iter %d/%d",
                     iter + 1, iterations);
          return 1;
        }

      pthread_join(waiter, NULL);
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);

      if (st.wait_err != 0)
        {
          sigaction(SIGUSR1, &oldsa, NULL);
          ptc_detail("pthread_cond_wait returned %d (expected 0) at iter %d",
                     st.wait_err, iter + 1);
          return 1;
        }

      total_spurious += st.spurious_wakeups;
    }

  sigaction(SIGUSR1, &oldsa, NULL);
  ptc_detail("iterations=%d sig_hits=%d spurious=%d",
             iterations, (int)g_cond_sig_hits, total_spurious);
  return 0;
}

/* ---------- Case 4: cond_broadcast_livelock ---------- */

struct cond_livelock_state
{
  pthread_mutex_t mtx;
  pthread_cond_t  cond;
  int             ready;
  int             stop;
  int             wakes;
  int             wait_err;
  int             bcast_err;
};

static void *cond_livelock_waiter(void *arg)
{
  struct cond_livelock_state *st = (struct cond_livelock_state *)arg;
  int ret;

  ptc_pin_cpu(0);

  pthread_mutex_lock(&st->mtx);
  st->ready = 1;
  while (!st->stop)
    {
      ret = pthread_cond_wait(&st->cond, &st->mtx);
      if (ret != 0)
        {
          st->wait_err = ret;
          break;
        }

      st->wakes++;
    }

  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

static void *cond_livelock_broadcaster(void *arg)
{
  struct cond_livelock_state *st = (struct cond_livelock_state *)arg;
  int ret;

  ptc_pin_cpu(0);

  /* Wait until the higher-priority waiter has entered pthread_cond_wait. */

  for (; ; )
    {
      int rdy;

      pthread_mutex_lock(&st->mtx);
      rdy = st->ready;
      pthread_mutex_unlock(&st->mtx);
      if (rdy)
        {
          break;
        }

      usleep(1000);
    }

  /* Broadcast WITHOUT holding the mutex (legal POSIX).  With an unbounded
   * broadcast loop, the higher-priority waiter preempts, sees stop == 0,
   * re-waits, and the broadcaster loops forever (watchdog FAIL).
   */

  ret = pthread_cond_broadcast(&st->cond);
  if (ret != 0)
    {
      st->bcast_err = ret;
    }

  pthread_mutex_lock(&st->mtx);
  st->stop = 1;
  pthread_cond_broadcast(&st->cond);
  pthread_mutex_unlock(&st->mtx);
  return NULL;
}

int ptc_cond_broadcast_livelock(int iterations)
{
  struct sched_param sp;
  int policy;
  int base_prio;
  int total_wakes = 0;
  int iter;

  if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0)
    {
      base_prio = sp.sched_priority;
    }
  else
    {
      base_prio = 100;
    }

  for (iter = 0; iter < iterations; iter++)
    {
      struct cond_livelock_state st;
      pthread_t waiter;
      pthread_t bcast;
      pthread_attr_t w_attr;
      pthread_attr_t b_attr;
      struct sched_param w_sp;
      struct sched_param b_sp;
      int w_prio = base_prio > 20 ? base_prio - 5 : base_prio;
      int b_prio = base_prio > 20 ? base_prio - 10 : base_prio;

      pthread_mutex_init(&st.mtx, NULL);
      pthread_cond_init(&st.cond, NULL);
      st.ready = 0;
      st.stop = 0;
      st.wakes = 0;
      st.wait_err = 0;
      st.bcast_err = 0;

      pthread_attr_init(&w_attr);
      w_sp.sched_priority = w_prio;
      pthread_attr_setschedparam(&w_attr, &w_sp);
#ifdef CONFIG_SMP
      {
        cpu_set_t set;

        CPU_ZERO(&set);
        CPU_SET(0, &set);
        pthread_attr_setaffinity_np(&w_attr, sizeof(set), &set);
      }
#endif

      pthread_attr_init(&b_attr);
      b_sp.sched_priority = b_prio;
      pthread_attr_setschedparam(&b_attr, &b_sp);
#ifdef CONFIG_SMP
      {
        cpu_set_t set;

        CPU_ZERO(&set);
        CPU_SET(0, &set);
        pthread_attr_setaffinity_np(&b_attr, sizeof(set), &set);
      }
#endif

      if (pthread_create(&waiter, &w_attr, cond_livelock_waiter, &st) != 0)
        {
          pthread_attr_destroy(&w_attr);
          pthread_attr_destroy(&b_attr);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("failed to create waiter at iter %d", iter);
          return 1;
        }

      if (pthread_create(&bcast, &b_attr,
                         cond_livelock_broadcaster, &st) != 0)
        {
          pthread_mutex_lock(&st.mtx);
          st.stop = 1;
          pthread_cond_broadcast(&st.cond);
          pthread_mutex_unlock(&st.mtx);
          pthread_join(waiter, NULL);
          pthread_attr_destroy(&w_attr);
          pthread_attr_destroy(&b_attr);
          pthread_cond_destroy(&st.cond);
          pthread_mutex_destroy(&st.mtx);
          ptc_detail("failed to create broadcaster at iter %d", iter);
          return 1;
        }

      pthread_attr_destroy(&w_attr);
      pthread_attr_destroy(&b_attr);

      pthread_join(bcast, NULL);
      pthread_join(waiter, NULL);
      pthread_cond_destroy(&st.cond);
      pthread_mutex_destroy(&st.mtx);

      if (st.wait_err != 0 || st.bcast_err != 0)
        {
          ptc_detail("err at iter %d/%d: wait=%d bcast=%d",
                     iter + 1, iterations, st.wait_err, st.bcast_err);
          return 1;
        }

      total_wakes += st.wakes;
    }

  ptc_detail("iterations=%d wakes=%d", iterations, total_wakes);
  return 0;
}
