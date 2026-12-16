/****************************************************************************
 * apps/testing/ostest/siginfo.c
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
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define SIGINFO_SIGNAL  SIGUSR1
#define SIGINFO_VALUE   42
#define OVERRUN_SIGNAL  SIGRTMIN

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile int g_siginfo_count;
static siginfo_t g_siginfo;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void siginfo_action(int signo, FAR siginfo_t *info,
                           FAR void *ucontext)
{
  memcpy(&g_siginfo, info, sizeof(siginfo_t));
  g_siginfo_count++;
}

static void siginfo_check(FAR const char *what, int code)
{
  int i;

  /* kill() can deliver the signal to another thread of the process */

  for (i = 0; i < 100 && g_siginfo_count == 0; i++)
    {
      usleep(10 * 1000);
    }

  if (g_siginfo_count != 1 || g_siginfo.si_signo != SIGINFO_SIGNAL ||
      g_siginfo.si_code != code || g_siginfo.si_errno != 0 ||
      g_siginfo.si_band != 0)
    {
      printf("siginfo_test: ERROR %s: count=%d signo=%d code=%d "
             "errno=%d band=%ld (expected 1 %d %d 0 0)\n",
             what, g_siginfo_count, g_siginfo.si_signo, g_siginfo.si_code,
             g_siginfo.si_errno, g_siginfo.si_band, SIGINFO_SIGNAL, code);
      ASSERT(false);
    }

  g_siginfo_count = 0;
  memset(&g_siginfo, 0xff, sizeof(siginfo_t));
}

#ifndef CONFIG_DISABLE_POSIX_TIMERS
static timer_t overrun_start(int period_ms)
{
  struct itimerspec its;
  struct sigevent sev;
  timer_t timerid;
  int ret;

  memset(&sev, 0, sizeof(sev));
  sev.sigev_notify = SIGEV_SIGNAL;
  sev.sigev_signo  = OVERRUN_SIGNAL;

  ret = timer_create(CLOCK_MONOTONIC, &sev, &timerid);
  ASSERT(ret == OK);

  its.it_value.tv_sec  = 0;
  its.it_value.tv_nsec = period_ms * 1000000;
  its.it_interval      = its.it_value;

  ret = timer_settime(timerid, 0, &its, NULL);
  ASSERT(ret == OK);
  return timerid;
}

static void overrun_accept(FAR siginfo_t *info)
{
  struct timespec ts;
  sigset_t set;
  int ret;

  ts.tv_sec  = 1;
  ts.tv_nsec = 0;
  sigemptyset(&set);
  sigaddset(&set, OVERRUN_SIGNAL);

  ret = sigtimedwait(&set, info, &ts);
  ASSERT(ret == OVERRUN_SIGNAL);
}

static void overrun_stop(timer_t timerid)
{
  struct timespec ts;
  sigset_t set;

  timer_delete(timerid);

  /* Take a signal of the timer that still waits */

  ts.tv_sec  = 0;
  ts.tv_nsec = 0;
  sigemptyset(&set);
  sigaddset(&set, OVERRUN_SIGNAL);

  while (sigtimedwait(&set, NULL, &ts) == OVERRUN_SIGNAL)
    {
    }
}

static void delaytimer_test(void)
{
  siginfo_t info;
  timer_t timerid;
  int count;

  /* A 5 ms periodic timer whose signal waits 500 ms has about 99
   * overruns.  DELAYTIMER_MAX must not stop the count at
   * _POSIX_DELAYTIMER_MAX (32).
   */

  timerid = overrun_start(5);
  usleep(500 * 1000);
  overrun_accept(&info);
  count = timer_getoverrun(timerid);
  overrun_stop(timerid);

  if (count <= _POSIX_DELAYTIMER_MAX)
    {
      printf("siginfo_test: ERROR timer_getoverrun()=%d (expected more "
             "than %d)\n", count, _POSIX_DELAYTIMER_MAX);
      ASSERT(false);
    }

  printf("siginfo_test: timer_getoverrun()=%d\n", count);
}

static void overrun_test(void)
{
  siginfo_t info;
  timer_t timerid;
  int first;
  int late;

  /* A 20 ms periodic timer whose signal waits 400 ms has about 19
   * overruns.  si_overrun gives the count when the signal is accepted,
   * and timer_getoverrun() gives the same count, also 200 ms later while
   * the next signal of the timer waits.
   */

  timerid = overrun_start(20);
  usleep(400 * 1000);
  overrun_accept(&info);
  first = timer_getoverrun(timerid);
  usleep(200 * 1000);
  late = timer_getoverrun(timerid);
  overrun_stop(timerid);

  if (info.si_code != SI_TIMER || info.si_overrun < 10 ||
      info.si_overrun != first || late != first)
    {
      printf("siginfo_test: ERROR si_code=%d si_overrun=%d, "
             "timer_getoverrun()=%d, 200 ms later %d (expected %d, "
             "10 or more, the same three times)\n",
             info.si_code, info.si_overrun, first, late, SI_TIMER);
      ASSERT(false);
    }

  printf("siginfo_test: si_overrun=%d\n", info.si_overrun);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void siginfo_test(void)
{
  struct sigaction act;
  struct sigaction oact;
  union sigval value;
  sigset_t oset;
  sigset_t set;
  int ret;

  printf("siginfo_test: Checking the siginfo_t of a signal\n");

  /* si_errno is an int, as POSIX declares it */

  if (sizeof(g_siginfo.si_errno) != sizeof(int))
    {
      printf("siginfo_test: ERROR sizeof(si_errno)=%zu (expected %zu)\n",
             sizeof(g_siginfo.si_errno), sizeof(int));
      ASSERT(false);
    }

  memset(&act, 0, sizeof(act));
  act.sa_sigaction = siginfo_action;
  act.sa_flags     = SA_SIGINFO;
  sigemptyset(&act.sa_mask);

  ret = sigaction(SIGINFO_SIGNAL, &act, &oact);
  ASSERT(ret == OK);

  sigemptyset(&set);
  sigaddset(&set, SIGINFO_SIGNAL);
  ret = sigprocmask(SIG_UNBLOCK, &set, &oset);
  ASSERT(ret == OK);

  /* No error is associated with these signals: si_errno is 0.  No
   * signal-driven I/O sends them: si_band is 0.
   */

  g_siginfo_count = 0;
  memset(&g_siginfo, 0xff, sizeof(siginfo_t));

  ret = kill(getpid(), SIGINFO_SIGNAL);
  ASSERT(ret == OK);
  siginfo_check("kill()", SI_USER);

  ret = pthread_kill(pthread_self(), SIGINFO_SIGNAL);
  ASSERT(ret == OK);
  siginfo_check("pthread_kill()", SI_USER);

  ret = raise(SIGINFO_SIGNAL);
  ASSERT(ret == OK);
  siginfo_check("raise()", SI_USER);

  value.sival_int = SIGINFO_VALUE;
  ret = sigqueue(getpid(), SIGINFO_SIGNAL, value);
  ASSERT(ret == OK);
  siginfo_check("sigqueue()", SI_QUEUE);

#ifndef CONFIG_DISABLE_POSIX_TIMERS
  /* The overrun count of a timer whose signal waits */

  sigemptyset(&set);
  sigaddset(&set, OVERRUN_SIGNAL);
  ret = sigprocmask(SIG_BLOCK, &set, NULL);
  ASSERT(ret == OK);

  delaytimer_test();
  overrun_test();
#endif

  sigprocmask(SIG_SETMASK, &oset, NULL);
  sigaction(SIGINFO_SIGNAL, &oact, NULL);

  printf("siginfo_test: done\n");
}
