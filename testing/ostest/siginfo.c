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
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define SIGINFO_SIGNAL  SIGUSR1
#define SIGINFO_VALUE   42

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

  sigprocmask(SIG_SETMASK, &oset, NULL);
  sigaction(SIGINFO_SIGNAL, &oact, NULL);

  printf("siginfo_test: done\n");
}
