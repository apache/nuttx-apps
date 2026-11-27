/****************************************************************************
 * apps/testing/sched/pthread_conformance/case_timer.c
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
 * Timed-wait and ESP32-S3 PSRAM SMP atomic conformance cases (Step 0 Task 6a
 *
 * Oracles assert only what POSIX guarantees:
 *   - CLOCK_MONOTONIC never goes backwards or jumps forward excessively.
 *   - Timed waits (nanosleep, sem_timedwait, pthread_cond_timedwait,
 *     pthread_mutex_timedlock, mq_timedreceive) never return early on the
 *     clock they wait on, and complete within a generous hang threshold.
 *     Lateness is reported as a measurement, never gated.
 *   - Concurrent atomic operations and heap-allocated synchronization
 *     primitives (including in external PSRAM under SPIRAM_USER_HEAP)
 *     preserve exact counts and never wedge across CPUs.
 *   - Hang detection uses a hardware-counter / cycle-counter spinner rather
 *     than a timed wait.
 *
 * **************************************************************************
 */

/****************************************************************************
 * Included Files
 * **************************************************************************
 */

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ptc.h"

/****************************************************************************
 * Pre-processor Definitions
 * **************************************************************************
 */

#define TIMER_TICK_US       CONFIG_USEC_PER_TICK
#define TIMER_HANG_MS       4000
#define TIMER_JUMP_MAX_MS   500

/****************************************************************************
 * Private Functions
 * **************************************************************************
 */

static inline uint64_t ts_to_ns(const struct timespec *ts)
{
  return (uint64_t)ts->tv_sec * 1000000000ULL + (uint64_t)ts->tv_nsec;
}

static void add_ns(struct timespec *ts, uint64_t ns)
{
  uint64_t total = (uint64_t)ts->tv_nsec + ns;

  ts->tv_sec += (time_t)(total / 1000000000ULL);
  ts->tv_nsec = (long)(total % 1000000000ULL);
}

static inline uint64_t mono_ns(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts_to_ns(&ts);
}

#if defined(__XTENSA__)
static inline uint32_t read_ccount(void)
{
  uint32_t c;

  __asm__ __volatile__("rsr.ccount %0" : "=a"(c));
  return c;
}
#endif

/* Spin-wait for *flag to become non-zero using the hardware cycle counter
 * (on Xtensa) or CLOCK_MONOTONIC (elsewhere), never a timed wait.
 * Returns true if flag became non-zero before timeout_ms, false on hang.
 */

static bool spin_wait_flag(volatile int *flag, uint32_t timeout_ms)
{
#if defined(__XTENSA__)
  uint32_t last = read_ccount();
  uint64_t elapsed = 0;

  /* 240 MHz worst-case CPU clock on ESP32-S3: 240,000 cycles/ms */

  uint64_t limit = (uint64_t)timeout_ms * 240000ULL;

  while (*flag == 0)
    {
      uint32_t now = read_ccount();

      elapsed += (uint32_t)(now - last);
      last = now;
      if (elapsed >= limit)
        {
          return false;
        }
    }

  return true;
#else
  uint64_t start = mono_ns();
  uint64_t limit = (uint64_t)timeout_ms * 1000000ULL;

  while (*flag == 0)
    {
      if (mono_ns() - start >= limit)
        {
          return false;
        }

      sched_yield();
    }

  return true;
#endif
}

static void set_attr_prio(pthread_attr_t *attr, int prio)
{
  struct sched_param sp;

  memset(&sp, 0, sizeof(sp));
  sp.sched_priority = prio;
  pthread_attr_setschedpolicy(attr, SCHED_FIFO);
  pthread_attr_setschedparam(attr, &sp);
  pthread_attr_setinheritsched(attr, PTHREAD_EXPLICIT_SCHED);
}

static void pin_attr(pthread_attr_t *attr, int cpu)
{
#ifdef CONFIG_SMP
  if (cpu >= 0 && cpu < CPU_SETSIZE)
    {
      cpu_set_t set;

      CPU_ZERO(&set);
      CPU_SET(cpu, &set);
      pthread_attr_setaffinity_np(attr, sizeof(set), &set);
    }
#else
  (void)attr;
  (void)cpu;
#endif
}

static void pin_self(int cpu)
{
#ifdef CONFIG_SMP
  if (cpu >= 0 && cpu < CPU_SETSIZE)
    {
      cpu_set_t set;

      CPU_ZERO(&set);
      CPU_SET(cpu, &set);
      pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    }
#else
  (void)cpu;
#endif
}

/* Busy spinner thread used to keep the peer CPU active. */

struct peer_spinner
{
  volatile int stop;
  volatile int started;
  volatile uint32_t spins;
};

#ifdef CONFIG_SMP
static void *peer_spin_fn(void *arg)
{
  struct peer_spinner *sp = (struct peer_spinner *)arg;

  sp->started = 1;
  while (!sp->stop)
    {
      sp->spins++;
    }

  return NULL;
}
#endif

/* -------------------------------------------------------------------------
 * Case 1: timer_psram_atomic_contention
 * Directly targets ESP32-S3 s32c1i on external PSRAM (SPIRAM_USER_HEAP):
 * two threads pinned to CPU 0 and CPU 1 contend on heap-allocated
 * (malloc -> PSRAM) atomic counter, pthread_mutex_t, and sem_t.
 * -------------------------------------------------------------------------
 */

struct psram_atomic_ctx
{
  volatile uint32_t counter;
  pthread_mutex_t mtx;
  sem_t sem;
  volatile uint32_t mtx_counter;
  volatile int start_go;
  volatile int done_count;
  int iters;
  int err;
};

static void *psram_worker(void *arg)
{
  struct psram_atomic_ctx *ctx = (struct psram_atomic_ctx *)arg;
  int i;

  while (!ctx->start_go)
    {
    }

  for (i = 0; i < ctx->iters; i++)
    {
      __atomic_fetch_add(&ctx->counter, 1U, __ATOMIC_ACQ_REL);

      if (pthread_mutex_lock(&ctx->mtx) != 0)
        {
          ctx->err = 1;
          break;
        }

      ctx->mtx_counter++;
      if (pthread_mutex_unlock(&ctx->mtx) != 0)
        {
          ctx->err = 2;
          break;
        }

      if ((i & 7) == 0)
        {
          sem_post(&ctx->sem);
          if (sem_wait(&ctx->sem) != 0)
            {
              ctx->err = 3;
              break;
            }
        }
    }

  __atomic_fetch_add(&ctx->done_count, 1, __ATOMIC_ACQ_REL);
  return NULL;
}

int ptc_timer_psram_atomic_contention(int iterations)
{
  struct psram_atomic_ctx *ctx;
  pthread_t t0;
  pthread_t t1;
  pthread_attr_t a0;
  pthread_attr_t a1;
  uint32_t want;
  int rc = 0;

  ctx = (struct psram_atomic_ctx *)malloc(sizeof(*ctx));
  if (ctx == NULL)
    {
      ptc_detail("malloc failed");
      return 1;
    }

  memset(ctx, 0, sizeof(*ctx));
  ctx->iters = iterations;
  pthread_mutex_init(&ctx->mtx, NULL);
  sem_init(&ctx->sem, 0, 0);

  pthread_attr_init(&a0);
  pthread_attr_init(&a1);
  pin_attr(&a0, 0);
  pin_attr(&a1, 1);

  {
    int r0;
    int r1;

    r0 = pthread_create(&t0, &a0, psram_worker, ctx);
    if (r0 != 0)
      {
        ptc_detail("pthread_create t0 failed err=%d", r0);
        sem_destroy(&ctx->sem);
        pthread_mutex_destroy(&ctx->mtx);
        free(ctx);
        return 1;
      }

    r1 = pthread_create(&t1, &a1, psram_worker, ctx);
    if (r1 != 0)
      {
        ctx->iters = 0;
        ctx->start_go = 1;
        pthread_join(t0, NULL);
        ptc_detail("pthread_create t1 failed err=%d", r1);
        sem_destroy(&ctx->sem);
        pthread_mutex_destroy(&ctx->mtx);
        free(ctx);
        return 1;
      }
  }

  ctx->start_go = 1;

  /* Wait for both workers using hardware-counter spin (no timed wait) */

  {
    volatile int both_done = 0;
#if defined(__XTENSA__)
    uint32_t last = read_ccount();
    uint64_t elapsed = 0;
    uint64_t limit = (uint64_t)TIMER_HANG_MS * 240000ULL;

    while (ctx->done_count < 2)
      {
        uint32_t now = read_ccount();

        elapsed += (uint32_t)(now - last);
        last = now;
        if (elapsed >= limit)
          {
            break;
          }
      }

    both_done = (ctx->done_count >= 2);
#else
    uint64_t start = mono_ns();

    while (ctx->done_count < 2)
      {
        if (mono_ns() - start >= (uint64_t)TIMER_HANG_MS * 1000000ULL)
          {
            break;
          }

        sched_yield();
      }

    both_done = (ctx->done_count >= 2);
#endif
    if (!both_done)
      {
        ptc_detail("hang after %dms ptr=%p done=%d counter=%lu mtx=%lu",
                   TIMER_HANG_MS, (void *)ctx, (int)ctx->done_count,
                   (unsigned long)ctx->counter,
                   (unsigned long)ctx->mtx_counter);
        return 1;
      }
  }

  {
    int j0 = pthread_join(t0, NULL);
    int j1 = pthread_join(t1, NULL);

    if (j0 != 0 || j1 != 0)
      {
        ptc_detail("pthread_join failed j0=%d j1=%d", j0, j1);
        sem_destroy(&ctx->sem);
        pthread_mutex_destroy(&ctx->mtx);
        free(ctx);
        return 1;
      }
  }

  want = (uint32_t)iterations * 2U;
  if (ctx->err != 0 || ctx->counter != want || ctx->mtx_counter != want)
    {
      ptc_detail("mismatch ptr=%p err=%d atomic=%lu/%lu mtx=%lu/%lu",
                 (void *)ctx, ctx->err,
                 (unsigned long)ctx->counter, (unsigned long)want,
                 (unsigned long)ctx->mtx_counter, (unsigned long)want);
      rc = 1;
    }
  else
    {
      ptc_detail("ptr=%p iters=%d atomic=%lu mtx=%lu",
                 (void *)ctx, iterations,
                 (unsigned long)ctx->counter,
                 (unsigned long)ctx->mtx_counter);
    }

  sem_destroy(&ctx->sem);
  pthread_mutex_destroy(&ctx->mtx);
  free(ctx);
  return rc;
}

/* -------------------------------------------------------------------------
 * Case 2: timer_clock_monotonic
 * Two spinners pinned to CPU 0 and CPU 1 assert CLOCK_MONOTONIC never goes
 * backwards or jumps forward by more than TIMER_JUMP_MAX_MS.
 * -------------------------------------------------------------------------
 */

struct mono_ctx
{
  int iters;
  volatile int fail;
  uint64_t prev_ns;
  uint64_t curr_ns;
  uint64_t max_step_ns;
};

static void *mono_worker(void *arg)
{
  struct mono_ctx *c = (struct mono_ctx *)arg;
  uint64_t prev = mono_ns();
  uint64_t max_step = 0;
  int i;

  for (i = 0; i < c->iters; i++)
    {
      uint64_t cur = mono_ns();

      if (cur < prev)
        {
          c->prev_ns = prev;
          c->curr_ns = cur;
          c->fail = 1;
          return NULL;
        }

      if (cur - prev > (uint64_t)TIMER_JUMP_MAX_MS * 1000000ULL)
        {
          c->prev_ns = prev;
          c->curr_ns = cur;
          c->fail = 2;
          return NULL;
        }

      if (cur - prev > max_step)
        {
          max_step = cur - prev;
        }

      prev = cur;
    }

  c->max_step_ns = max_step;
  return NULL;
}

int ptc_timer_clock_monotonic(int iterations)
{
  struct mono_ctx c0;
  struct mono_ctx c1;
  pthread_t t0;
  pthread_t t1;
  pthread_attr_t a0;
  pthread_attr_t a1;

  memset(&c0, 0, sizeof(c0));
  memset(&c1, 0, sizeof(c1));
  c0.iters = iterations;
  c1.iters = iterations;

  pthread_attr_init(&a0);
  pthread_attr_init(&a1);
  pin_attr(&a0, 0);
  pin_attr(&a1, 1);

  {
    int r0;
    int r1;
    int j0;
    int j1;

    r0 = pthread_create(&t0, &a0, mono_worker, &c0);
    if (r0 != 0)
      {
        ptc_detail("pthread_create t0 failed err=%d", r0);
        return 1;
      }

    r1 = pthread_create(&t1, &a1, mono_worker, &c1);
    if (r1 != 0)
      {
        pthread_join(t0, NULL);
        ptc_detail("pthread_create t1 failed err=%d", r1);
        return 1;
      }

    j0 = pthread_join(t0, NULL);
    j1 = pthread_join(t1, NULL);
    if (j0 != 0 || j1 != 0)
      {
        ptc_detail("pthread_join failed j0=%d j1=%d", j0, j1);
        return 1;
      }
  }

  if (c0.fail != 0 || c1.fail != 0)
    {
      struct mono_ctx *f = c0.fail ? &c0 : &c1;

      ptc_detail("cpu%d fail=%d prev=%llu curr=%llu",
                 c0.fail ? 0 : 1, (int)f->fail,
                 (unsigned long long)f->prev_ns,
                 (unsigned long long)f->curr_ns);
      return 1;
    }

  ptc_detail("iters=%d max_step_us=%llu/%llu",
             iterations,
             (unsigned long long)(c0.max_step_ns / 1000ULL),
             (unsigned long long)(c1.max_step_ns / 1000ULL));
  return 0;
}

/* -------------------------------------------------------------------------
 * Case 3: timer_sleep_storm
 * Threads pinned to CPU 0, CPU 1, and unpinned loop nanosleep with delays
 * straddling the tick boundary (CONFIG_USEC_PER_TICK), both with peer CPU
 * idle and with peer CPU spinning.
 * -------------------------------------------------------------------------
 */

struct sleep_ctx
{
  int iters;
  volatile int done;
  int fail;
  int early_iter;
  int64_t early_ns;
  uint64_t max_late_ns;
};

static void *sleep_worker(void *arg)
{
  static const uint32_t delays_us[4] =
    {
      TIMER_TICK_US / 2,
      TIMER_TICK_US,
      TIMER_TICK_US + TIMER_TICK_US / 2,
      TIMER_TICK_US * 2 + TIMER_TICK_US / 2
    };

  struct sleep_ctx *c = (struct sleep_ctx *)arg;
  int i;

  for (i = 0; i < c->iters; i++)
    {
      uint32_t d_us = delays_us[i & 3];
      uint64_t req_ns = (uint64_t)d_us * 1000ULL;
      struct timespec req;
      uint64_t t0;
      uint64_t t1;
      uint64_t elapsed;

      req.tv_sec = 0;
      req.tv_nsec = (long)req_ns;

      t0 = mono_ns();
      if (nanosleep(&req, NULL) != 0 && errno != EINTR)
        {
          c->fail = 1;
          c->early_iter = i;
          break;
        }

      t1 = mono_ns();
      if (t1 < t0)
        {
          c->fail = 2;
          c->early_iter = i;
          break;
        }

      elapsed = t1 - t0;

      /* POSIX nanosleep must sleep at least req.  Because CLOCK_MONOTONIC
       * is tick-granular (CONFIG_USEC_PER_TICK), measuring t1 - t0 across
       * a mid-tick start introduces up to 1 tick of quantization error.
       */

      if (elapsed + (uint64_t)TIMER_TICK_US * 1000ULL < req_ns)
        {
          c->fail = 3;
          c->early_iter = i;
          c->early_ns = (int64_t)(req_ns - elapsed);
          break;
        }

      if (elapsed > req_ns && (elapsed - req_ns) > c->max_late_ns)
        {
          c->max_late_ns = elapsed - req_ns;
        }
    }

  c->done = 1;
  return NULL;
}

static int run_sleep_phase(int cpu, int iters, bool spin_peer,
                           uint64_t *max_late_us)
{
  struct sleep_ctx ctx;
  struct peer_spinner sp;
  pthread_t wt;
  pthread_t st;
  pthread_attr_t wa;
  pthread_attr_t sa;
  bool has_spin = false;

  memset(&ctx, 0, sizeof(ctx));
  memset(&sp, 0, sizeof(sp));
  ctx.iters = iters;

#ifdef CONFIG_SMP
  if (spin_peer && CPU_SETSIZE > 1)
    {
      int sr;

      pthread_attr_init(&sa);
      set_attr_prio(&sa, 50);
      pin_attr(&sa, (cpu == 0) ? 1 : 0);
      sr = pthread_create(&st, &sa, peer_spin_fn, &sp);
      if (sr != 0)
        {
          ptc_detail("peer spinner pthread_create failed err=%d cpu=%d",
                     sr, cpu);
          return 1;
        }

      has_spin = true;
      spin_wait_flag(&sp.started, 500);
    }
#else
  (void)spin_peer;
  (void)st;
  (void)sa;
#endif

  pthread_attr_init(&wa);
  set_attr_prio(&wa, 120);
  pin_attr(&wa, cpu);
  {
    int wr = pthread_create(&wt, &wa, sleep_worker, &ctx);

    if (wr != 0)
      {
        if (has_spin)
          {
            sp.stop = 1;
            pthread_join(st, NULL);
          }

        ptc_detail("sleep_worker pthread_create failed err=%d cpu=%d "
            "spin=%d",
                   wr, cpu, spin_peer ? 1 : 0);
        return 1;
      }
  }

  if (!spin_wait_flag(&ctx.done, TIMER_HANG_MS))
    {
      ptc_detail("hang cpu=%d spin=%d tick_us=%d",
                 cpu, spin_peer ? 1 : 0, TIMER_TICK_US);
      if (has_spin)
        {
          sp.stop = 1;
          pthread_join(st, NULL);
        }

      return 1;
    }

  {
    int jw = pthread_join(wt, NULL);
    int js = 0;

    if (has_spin)
      {
        sp.stop = 1;
        js = pthread_join(st, NULL);
      }

    if (jw != 0 || js != 0)
      {
        ptc_detail("pthread_join failed jw=%d js=%d cpu=%d spin=%d",
                   jw, js, cpu, spin_peer ? 1 : 0);
        return 1;
      }
  }

  if (ctx.fail != 0)
    {
      ptc_detail("fail=%d cpu=%d spin=%d iter=%d early_ns=%lld",
                 ctx.fail, cpu, spin_peer ? 1 : 0, ctx.early_iter,
                 (long long)ctx.early_ns);
      return 1;
    }

  if (ctx.max_late_ns / 1000ULL > *max_late_us)
    {
      *max_late_us = ctx.max_late_ns / 1000ULL;
    }

  return 0;
}

int ptc_timer_sleep_storm(int iterations)
{
  static const int cpus[3] =
    {
      0, 1, -1
    };

  uint64_t max_late_us = 0;
  int p;
  int s;

  for (s = 0; s < 2; s++)
    {
      for (p = 0; p < 3; p++)
        {
          if (run_sleep_phase(cpus[p], iterations, s == 1,
              &max_late_us) != 0)
            {
              return 1;
            }
        }
    }

  ptc_detail("iters=%d tick_us=%d max_late_us=%llu",
             iterations, TIMER_TICK_US, (unsigned long long)max_late_us);
  return 0;
}

/* -------------------------------------------------------------------------
 * Case 4: timer_timedwait_cross
 * sem_timedwait, pthread_cond_timedwait, pthread_mutex_timedlock, and
 * mq_timedreceive timeouts armed on CPU 0 (with heap-allocated primitives),
 * with peer CPU idle and then spinning.
 * -------------------------------------------------------------------------
 */

struct cross_ctx
{
  int iters;
  volatile int done;
  int fail;
  const char *which;
  int got_err;
  uint64_t max_late_us;
  uint32_t spurious_wakeups;
};

struct mtx_holder_ctx
{
  pthread_mutex_t *mtx;
  volatile int locked;
  volatile int release;
};

static void *mtx_holder_fn(void *arg)
{
  struct mtx_holder_ctx *h = (struct mtx_holder_ctx *)arg;

  pthread_mutex_lock(h->mtx);
  h->locked = 1;
  while (!h->release)
    {
      sched_yield();
    }

  pthread_mutex_unlock(h->mtx);
  return NULL;
}

static void *cross_worker(void *arg)
{
  struct cross_ctx *c = (struct cross_ctx *)arg;
  sem_t *sem = (sem_t *)malloc(sizeof(sem_t));
  pthread_mutex_t *mtx = (pthread_mutex_t *)malloc(sizeof(pthread_mutex_t));
  pthread_mutex_t *cmtx = (pthread_mutex_t *)malloc(sizeof(pthread_mutex_t));
  pthread_cond_t *cond = (pthread_cond_t *)malloc(sizeof(pthread_cond_t));
  struct mtx_holder_ctx mh;
  pthread_t mht;
  pthread_attr_t mha;
  struct mq_attr attr;
  mqd_t mq;
  char mqname[32];
  int i;

  if (!sem || !mtx || !cmtx || !cond)
    {
      c->fail = 1;
      c->which = "malloc";
      goto out;
    }

  sem_init(sem, 0, 0);
  pthread_mutex_init(mtx, NULL);
  pthread_mutex_init(cmtx, NULL);
  pthread_cond_init(cond, NULL);

  memset(&mh, 0, sizeof(mh));
  mh.mtx = mtx;
  pthread_attr_init(&mha);
  set_attr_prio(&mha, 120);
  pin_attr(&mha, 1);
  {
    int mr = pthread_create(&mht, &mha, mtx_holder_fn, &mh);

    if (mr != 0)
      {
        c->fail = 9;
        c->which = "mtx_holder";
        c->got_err = mr;
        goto out_sync;
      }
  }

  spin_wait_flag(&mh.locked, 500);

  memset(&attr, 0, sizeof(attr));
  attr.mq_maxmsg = 2;
  attr.mq_msgsize = 8;
  snprintf(mqname, sizeof(mqname), "/ptc_tmq_%d", (int)getpid());
  mq_unlink(mqname);
  mq = mq_open(mqname, O_CREAT | O_RDWR, 0666, &attr);
  if (mq == (mqd_t)-1)
    {
      c->fail = 2;
      c->which = "mq_open";
      goto out_holder;
    }

  for (i = 0; i < c->iters; i++)
    {
      struct timespec abs_ts;
      struct timespec now_ts;
      uint64_t delay_ns = (uint64_t)(TIMER_TICK_US * 2) * 1000ULL;
      uint64_t t0;
      uint64_t t1;
      int ret;
      char buf[8];

      /* 1. sem_timedwait */

      clock_gettime(CLOCK_REALTIME, &abs_ts);
      t0 = ts_to_ns(&abs_ts);
      add_ns(&abs_ts, delay_ns);
      ret = sem_timedwait(sem, &abs_ts);
      clock_gettime(CLOCK_REALTIME, &now_ts);
      t1 = ts_to_ns(&now_ts);
      if (ret != -1 || errno != ETIMEDOUT)
        {
          c->fail = 3;
          c->which = "sem_timedwait";
          c->got_err = errno;
          break;
        }

      if (t1 < t0 + delay_ns - (uint64_t)TIMER_TICK_US * 1000ULL)
        {
          c->fail = 4;
          c->which = "sem_timedwait_early";
          break;
        }

      if (t1 > t0 + delay_ns &&
          (t1 - (t0 + delay_ns)) / 1000ULL > c->max_late_us)
        {
          c->max_late_us = (t1 - (t0 + delay_ns)) / 1000ULL;
        }

      /* 2. pthread_cond_timedwait (POSIX permits spurious 0 wakeups;
       *    re-wait on the same absolute deadline until ETIMEDOUT).
       */

      pthread_mutex_lock(cmtx);
      clock_gettime(CLOCK_REALTIME, &abs_ts);
      t0 = ts_to_ns(&abs_ts);
      add_ns(&abs_ts, delay_ns);
      do
        {
          ret = pthread_cond_timedwait(cond, cmtx, &abs_ts);
          if (ret == 0)
            {
              c->spurious_wakeups++;
            }
        }
      while (ret == 0);

      pthread_mutex_unlock(cmtx);
      clock_gettime(CLOCK_REALTIME, &now_ts);
      t1 = ts_to_ns(&now_ts);
      if (ret != ETIMEDOUT)
        {
          c->fail = 5;
          c->which = "cond_timedwait";
          c->got_err = ret;
          break;
        }

      if (t1 < t0 + delay_ns - (uint64_t)TIMER_TICK_US * 1000ULL)
        {
          c->fail = 6;
          c->which = "cond_timedwait_early";
          break;
        }

      /* 3. pthread_mutex_timedlock */

      clock_gettime(CLOCK_REALTIME, &abs_ts);
      t0 = ts_to_ns(&abs_ts);
      add_ns(&abs_ts, delay_ns);
      ret = pthread_mutex_timedlock(mtx, &abs_ts);
      clock_gettime(CLOCK_REALTIME, &now_ts);
      t1 = ts_to_ns(&now_ts);
      if (ret != ETIMEDOUT)
        {
          c->fail = 10;
          c->which = "mutex_timedlock";
          c->got_err = ret;
          break;
        }

      if (t1 < t0 + delay_ns - (uint64_t)TIMER_TICK_US * 1000ULL)
        {
          c->fail = 11;
          c->which = "mutex_timedlock_early";
          break;
        }

      /* 4. mq_timedreceive */

      clock_gettime(CLOCK_REALTIME, &abs_ts);
      t0 = ts_to_ns(&abs_ts);
      add_ns(&abs_ts, delay_ns);
      ret = (int)mq_timedreceive(mq, buf, sizeof(buf), NULL, &abs_ts);
      clock_gettime(CLOCK_REALTIME, &now_ts);
      t1 = ts_to_ns(&now_ts);
      if (ret != -1 || errno != ETIMEDOUT)
        {
          c->fail = 7;
          c->which = "mq_timedreceive";
          c->got_err = errno;
          break;
        }

      if (t1 < t0 + delay_ns - (uint64_t)TIMER_TICK_US * 1000ULL)
        {
          c->fail = 8;
          c->which = "mq_timedreceive_early";
          break;
        }
    }

  mq_close(mq);
  mq_unlink(mqname);

out_holder:
  mh.release = 1;
  {
    int jm = pthread_join(mht, NULL);

    if (jm != 0 && c->fail == 0)
      {
        c->fail = 12;
        c->which = "mtx_holder_join";
        c->got_err = jm;
      }
  }

out_sync:
  pthread_cond_destroy(cond);
  pthread_mutex_destroy(cmtx);
  pthread_mutex_destroy(mtx);
  sem_destroy(sem);
out:
  free(cond);
  free(cmtx);
  free(mtx);
  free(sem);
  c->done = 1;
  return NULL;
}

int ptc_timer_timedwait_cross(int iterations)
{
  uint64_t max_late_us = 0;
  uint32_t total_spurious = 0;
  int s;

  for (s = 0; s < 2; s++)
    {
      struct cross_ctx ctx;
      struct peer_spinner sp;
      pthread_t wt;
      pthread_t st;
      pthread_attr_t wa;
      pthread_attr_t sa;
      bool has_spin = false;
      int wr;
      int jw;
      int js = 0;

      memset(&ctx, 0, sizeof(ctx));
      memset(&sp, 0, sizeof(sp));
      ctx.iters = iterations;

#ifdef CONFIG_SMP
      if (s == 1 && CPU_SETSIZE > 1)
        {
          int sr;

          pthread_attr_init(&sa);
          set_attr_prio(&sa, 50);
          pin_attr(&sa, 1);
          sr = pthread_create(&st, &sa, peer_spin_fn, &sp);
          if (sr != 0)
            {
              ptc_detail("peer spinner pthread_create failed err=%d spin=%d",
                         sr, s);
              return 1;
            }

          has_spin = true;
          spin_wait_flag(&sp.started, 500);
        }
#else
      (void)st;
      (void)sa;
#endif

      pthread_attr_init(&wa);
      set_attr_prio(&wa, 120);
      pin_attr(&wa, 0);
      wr = pthread_create(&wt, &wa, cross_worker, &ctx);
      if (wr != 0)
        {
          if (has_spin)
            {
              sp.stop = 1;
              pthread_join(st, NULL);
            }

          ptc_detail("cross_worker pthread_create failed err=%d spin=%d",
                     wr, s);
          return 1;
        }

      if (!spin_wait_flag(&ctx.done, TIMER_HANG_MS * 2))
        {
          ptc_detail("hang spin=%d", s);
          if (has_spin)
            {
              sp.stop = 1;
              pthread_join(st, NULL);
            }

          return 1;
        }

      jw = pthread_join(wt, NULL);
      if (has_spin)
        {
          sp.stop = 1;
          js = pthread_join(st, NULL);
        }

      if (jw != 0 || js != 0)
        {
          ptc_detail("pthread_join failed jw=%d js=%d spin=%d", jw, js, s);
          return 1;
        }

      if (ctx.fail != 0)
        {
          ptc_detail("fail=%d which=%s err=%d spin=%d",
                     ctx.fail, ctx.which ? ctx.which : "?",
                     ctx.got_err, s);
          return 1;
        }

      total_spurious += ctx.spurious_wakeups;
      if (ctx.max_late_us > max_late_us)
        {
          max_late_us = ctx.max_late_us;
        }
    }

  ptc_detail("iters=%d tick_us=%d max_late_us=%llu spurious=%lu",
             iterations, TIMER_TICK_US, (unsigned long long)max_late_us,
             (unsigned long)total_spurious);
  return 0;
}

/* -------------------------------------------------------------------------
 * Case 5: timer_wd_cancel_race
 * Waiter on CPU 0 blocks in sem_timedwait (heap-allocated sem_t); poster on
 * CPU 1 posts at swept offsets around the timeout.
 * Oracle: both 0 and ETIMEDOUT observed, posts == ok_waits + final_sem,
 * and a following wait succeeds.
 * -------------------------------------------------------------------------
 */

struct race_ctx
{
  sem_t *sem;
  volatile int arm;
  volatile int stop;
  volatile uint32_t delay_us;
  volatile int posts;
};

static void *race_poster(void *arg)
{
  struct race_ctx *r = (struct race_ctx *)arg;
  int last_arm = 0;

  while (!r->stop)
    {
      int cur = r->arm;

      if (cur != last_arm)
        {
          struct timespec ts;

          last_arm = cur;
          ts.tv_sec = 0;
          ts.tv_nsec = (long)r->delay_us * 1000L;
          if (ts.tv_nsec > 0)
            {
              nanosleep(&ts, NULL);
            }

          sem_post(r->sem);
          r->posts++;
        }
      else
        {
          sched_yield();
        }
    }

  return NULL;
}

int ptc_timer_wd_cancel_race(int iterations)
{
  struct race_ctx r;
  pthread_t pt;
  pthread_attr_t pa;
  int ok_cnt = 0;
  int to_cnt = 0;
  int final_val = 0;
  int i;

  memset(&r, 0, sizeof(r));
  r.sem = (sem_t *)malloc(sizeof(sem_t));
  if (r.sem == NULL)
    {
      ptc_detail("malloc failed");
      return 1;
    }

  sem_init(r.sem, 0, 0);
  pin_self(0);

  pthread_attr_init(&pa);
  pin_attr(&pa, 1);
  if (pthread_create(&pt, &pa, race_poster, &r) != 0)
    {
      sem_destroy(r.sem);
      free(r.sem);
      ptc_detail("pthread_create failed");
      return 1;
    }

  for (i = 0; i < iterations; i++)
    {
      struct timespec abs_ts;
      int ret;

      /* Sweep poster delay from 0 to 4 ticks around a 2-tick wait */

      r.delay_us = (uint32_t)((i % 5) * TIMER_TICK_US);
      clock_gettime(CLOCK_REALTIME, &abs_ts);
      add_ns(&abs_ts, (uint64_t)(TIMER_TICK_US * 2) * 1000ULL);
      r.arm = i + 1;

      ret = sem_timedwait(r.sem, &abs_ts);
      if (ret == 0)
        {
          ok_cnt++;
        }
      else if (errno == ETIMEDOUT)
        {
          to_cnt++;
        }
      else
        {
          r.stop = 1;
          pthread_join(pt, NULL);
          sem_destroy(r.sem);
          free(r.sem);
          ptc_detail("unexpected errno=%d iter=%d", errno, i);
          return 1;
        }
    }

  /* Wait for poster to finish its last post */

  {
    struct timespec settle =
      {
        0, (long)(TIMER_TICK_US * 6) * 1000L
      };

    nanosleep(&settle, NULL);
  }

  r.stop = 1;
  {
    int jp = pthread_join(pt, NULL);

    if (jp != 0)
      {
        sem_destroy(r.sem);
        free(r.sem);
        ptc_detail("pthread_join failed err=%d", jp);
        return 1;
      }
  }

  sem_getvalue(r.sem, &final_val);

  /* Drain any residual tokens and verify a following wait works */

  while (sem_trywait(r.sem) == 0)
    {
    }

  sem_post(r.sem);
  {
    struct timespec abs_ts;

    clock_gettime(CLOCK_REALTIME, &abs_ts);
    add_ns(&abs_ts, (uint64_t)(TIMER_TICK_US * 10) * 1000ULL);
    if (sem_timedwait(r.sem, &abs_ts) != 0)
      {
        sem_destroy(r.sem);
        free(r.sem);
        ptc_detail("follow-up wait failed errno=%d", errno);
        return 1;
      }
  }

  sem_destroy(r.sem);
  free(r.sem);

  if (ok_cnt == 0 || to_cnt == 0 || (ok_cnt + final_val) != r.posts)
    {
      ptc_detail("accounting fail ok=%d to=%d final=%d posts=%d",
                 ok_cnt, to_cnt, final_val, (int)r.posts);
      return 1;
    }

  ptc_detail("iters=%d ok=%d to=%d final=%d posts=%d",
             iterations, ok_cnt, to_cnt, final_val, (int)r.posts);
  return 0;
}
