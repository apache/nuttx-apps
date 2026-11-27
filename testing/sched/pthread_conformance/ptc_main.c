/****************************************************************************
 * apps/testing/sched/pthread_conformance/ptc_main.c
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
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ptc.h"

/****************************************************************************
 * Private Data
 * **************************************************************************
 */

static char g_ptc_detail[192];

struct ptc_watchdog_state
{
  const char *case_name;
  pthread_mutex_t lock;
  pthread_cond_t done_cond;
  bool done;
};

/****************************************************************************
 * Private Functions
 * **************************************************************************
 */

static int ptc_selftest(int iterations)
{
  int i;

  for (i = 0; i < iterations; i++)
    {
      if (i < 0)
        {
          ptc_detail("impossible negative iteration %d", i);
          return 1;
        }
    }

  ptc_detail("iterations=%d", iterations);
  return 0;
}

static int ptc_selftest_fail(int iterations)
{
  ptc_detail("intentional failure (iterations=%d)", iterations);
  return 1;
}

static const struct ptc_case g_ptc_cases[] =
{
  PTC_CASE("selftest", ptc_selftest),
  PTC_CASE_EXCLUDED("selftest_fail", ptc_selftest_fail),
  PTC_CASE_ITERS("cond_broadcast_race", ptc_cond_broadcast_race, 120000),
  PTC_CASE_ITERS("cond_broadcast_all", ptc_cond_broadcast_all, 1050),
  PTC_CASE_ITERS("cond_wait_signal", ptc_cond_wait_signal, 10),
  PTC_CASE_ITERS("cond_broadcast_livelock", ptc_cond_broadcast_livelock, 5),
  PTC_CASE_ITERS("protect_uncontended", ptc_protect_uncontended, 5),
  PTC_CASE_ITERS("protect_contended_boost", ptc_protect_contended_boost, 5),
  PTC_CASE_ITERS("protect_violation", ptc_protect_violation, 5),
  PTC_CASE_ITERS("protect_nested", ptc_protect_nested, 5),
  PTC_CASE_ITERS("protect_nested_out_of_order",
                 ptc_protect_nested_out_of_order, 5),
  PTC_CASE_ITERS("protect_unlock_no_tail", ptc_protect_unlock_no_tail, 5),
  PTC_CASE_ITERS("protect_condwait", ptc_protect_condwait, 5),
  PTC_CASE_ITERS("protect_condtimedwait", ptc_protect_condtimedwait, 5),
  PTC_CASE_ITERS("protect_timedlock_timeout",
                 ptc_protect_timedlock_timeout, 5),
  PTC_CASE_ITERS("protect_signal_blocked_locker",
                 ptc_protect_signal_blocked_locker, 5),
  PTC_CASE_ITERS("protect_robust_owner_dead",
                 ptc_protect_robust_owner_dead, 5),
  PTC_CASE_ITERS("protect_setparam_while_holding",
                 ptc_protect_setparam_while_holding, 5),
  PTC_CASE_ITERS("getschedparam_base", ptc_getschedparam_base, 5),
  PTC_CASE_ITERS("protect_timedlock_violation",
                 ptc_protect_timedlock_violation, 5),
  PTC_CASE_ITERS("protect_timedlock_boost",
                 ptc_protect_timedlock_boost, 5),
  PTC_CASE_ITERS("protect_held_cap", ptc_protect_held_cap, 5),
  PTC_CASE_ITERS("setschedprio_lower_head", ptc_setschedprio_lower_head, 5),
  PTC_CASE_ITERS("setschedprio_raise_tail", ptc_setschedprio_raise_tail, 5),
  PTC_CASE_ITERS("setschedprio_unchanged", ptc_setschedprio_unchanged, 5),
  PTC_CASE_ITERS("sched_setparam_tail", ptc_sched_setparam_tail, 5),
  PTC_CASE_ITERS("peer_order_preserved", ptc_peer_order_preserved, 5),
  PTC_CASE_ITERS("inherit_basic", ptc_inherit_basic, 5),
  PTC_CASE_ITERS("inherit_chain", ptc_inherit_chain, 5),
  PTC_CASE_ITERS("inherit_chain_through_ceiling",
                 ptc_inherit_chain_through_ceiling, 5),
  PTC_CASE_ITERS("inherit_timeout", ptc_inherit_timeout, 5),
  PTC_CASE_ITERS("inherit_mixed_protect", ptc_inherit_mixed_protect, 5),
  PTC_CASE_ITERS("protect_mixed_inherit", ptc_protect_mixed_inherit, 5),
  PTC_CASE_ITERS("inherit_counting_sem", ptc_inherit_counting_sem, 5),
  PTC_CASE_ITERS("timer_psram_atomic_contention",
                 ptc_timer_psram_atomic_contention, 20000),
  PTC_CASE_ITERS("timer_clock_monotonic", ptc_timer_clock_monotonic, 5000),
  PTC_CASE_ITERS("timer_sleep_storm", ptc_timer_sleep_storm, 20),
  PTC_CASE_ITERS("timer_timedwait_cross", ptc_timer_timedwait_cross, 10),
  PTC_CASE_ITERS("timer_wd_cancel_race", ptc_timer_wd_cancel_race, 25),
};

#define PTC_N_CASES (sizeof(g_ptc_cases) / sizeof(g_ptc_cases[0]))

static void *ptc_watchdog_thread(void *arg)
{
  struct ptc_watchdog_state *wd = (struct ptc_watchdog_state *)arg;
  struct timespec ts;
  int ret;

  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += PTC_WATCHDOG_SEC;

  pthread_mutex_lock(&wd->lock);
  while (!wd->done)
    {
      ret = pthread_cond_timedwait(&wd->done_cond, &wd->lock, &ts);
      if (ret == ETIMEDOUT)
        {
          printf("PTC %s FAIL watchdog timeout (%ds)\n",
                 wd->case_name, PTC_WATCHDOG_SEC);
          fflush(stdout);
          pthread_mutex_unlock(&wd->lock);
          _exit(1);
        }
    }

  pthread_mutex_unlock(&wd->lock);
  return NULL;
}

static int run_one_case(const struct ptc_case *c, int iterations)
{
  struct ptc_watchdog_state wd;
  pthread_t wd_tid;
  bool wd_started = false;
  int rc;

  g_ptc_detail[0] = '\0';

  wd.case_name = c->name;
  wd.done = false;
  pthread_mutex_init(&wd.lock, NULL);
  pthread_cond_init(&wd.done_cond, NULL);

  if (pthread_create(&wd_tid, NULL, ptc_watchdog_thread, &wd) == 0)
    {
      wd_started = true;
    }
  else
    {
      printf("PTC %s FAIL failed to create watchdog thread\n", c->name);
      fflush(stdout);
      pthread_cond_destroy(&wd.done_cond);
      pthread_mutex_destroy(&wd.lock);
      return 1;
    }

  rc = c->fn(iterations);

  if (wd_started)
    {
      pthread_mutex_lock(&wd.lock);
      wd.done = true;
      pthread_cond_signal(&wd.done_cond);
      pthread_mutex_unlock(&wd.lock);
      pthread_join(wd_tid, NULL);
    }

  pthread_cond_destroy(&wd.done_cond);
  pthread_mutex_destroy(&wd.lock);

  {
    const char *status = (rc == PTC_RC_PASS) ? "PASS" :
                         (rc == PTC_RC_SKIP) ? "SKIP" : "FAIL";
    const char *fallback = (rc == PTC_RC_PASS) ? "ok" :
                           (rc == PTC_RC_SKIP) ? "skipped" : "failed";

    printf("PTC %s %s %s\n",
           c->name, status,
           g_ptc_detail[0] != '\0' ? g_ptc_detail : fallback);
    fflush(stdout);
  }

  return (rc == PTC_RC_PASS || rc == PTC_RC_SKIP) ? 0 : 1;
}

static void print_usage(void)
{
  printf("Usage: pthread_conformance [<case> [iterations] | all | "
      "--list]\n");
}

/****************************************************************************
 * Public Functions
 * **************************************************************************
 */

void ptc_detail(const char *fmt, ...)
{
  va_list ap;

  va_start(ap, fmt);
  vsnprintf(g_ptc_detail, sizeof(g_ptc_detail), fmt, ap);
  va_end(ap);
}

int main(int argc, FAR char *argv[])
{
  size_t i;
  int iterations = 0;
  int failures = 0;

  if (argc >= 2 && strcmp(argv[1], "--list") == 0)
    {
      for (i = 0; i < PTC_N_CASES; i++)
        {
          printf("%s%s\n", g_ptc_cases[i].name,
                 g_ptc_cases[i].default_run ? "" : " (excluded)");
        }

      return 0;
    }

  if (argc >= 2 && (strcmp(argv[1], "-h") == 0 ||
                    strcmp(argv[1], "--help") == 0))
    {
      print_usage();
      return 0;
    }

  if (argc == 1 || strcmp(argv[1], "all") == 0)
    {
      if (argc >= 3)
        {
          iterations = atoi(argv[2]);
          if (iterations < 1)
            {
              fprintf(stderr, "iterations must be >= 1\n");
              return 2;
            }
        }

      for (i = 0; i < PTC_N_CASES; i++)
        {
          int iters;

          if (!g_ptc_cases[i].default_run)
            {
              continue;
            }

          iters = iterations > 0 ? iterations : g_ptc_cases[i].default_iters;
          if (run_one_case(&g_ptc_cases[i], iters) != 0)
            {
              failures++;
            }
        }

      return failures == 0 ? 0 : 1;
    }

  if (argc >= 3)
    {
      iterations = atoi(argv[2]);
      if (iterations < 1)
        {
          fprintf(stderr, "iterations must be >= 1\n");
          return 2;
        }
    }

  for (i = 0; i < PTC_N_CASES; i++)
    {
      if (strcmp(g_ptc_cases[i].name, argv[1]) == 0)
        {
          int iters = iterations > 0 ? iterations :
                      g_ptc_cases[i].default_iters;

          return run_one_case(&g_ptc_cases[i], iters);
        }
    }

  printf("PTC %s FAIL unknown case\n", argv[1]);
  return 1;
}

