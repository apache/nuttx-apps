/****************************************************************************
 * apps/testing/ostest/sigprocmask.c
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

#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NSIGNALS 5

/****************************************************************************
 * Private Data
 ****************************************************************************/

static int g_some_signals[NSIGNALS] =
{
  SIGHUP,
  SIGQUIT,
  SIGTRAP,
  SIGBUS,
  SIGUSR1
};

#ifdef CONFIG_ENABLE_ALL_SIGNALS
static volatile int g_killstop_blocked;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void killstop_handler(int signo)
{
  sigset_t set;

  /* Record if SIGKILL or SIGSTOP is blocked while the handler runs */

  if (sigprocmask(SIG_SETMASK, NULL, &set) == OK)
    {
      g_killstop_blocked = sigismember(&set, SIGKILL) ||
                           sigismember(&set, SIGSTOP);
    }
}

static void killstop_test(void)
{
  struct sigaction act;
  struct sigaction oact;
  struct sigaction query;
  sigset_t oset;
  sigset_t set;
  int ret;

  /* A handler installed with a full sa_mask must not block SIGKILL and
   * SIGSTOP, and a query of the action must not show them.
   */

  act.sa_handler = killstop_handler;
  act.sa_flags   = 0;
  sigfillset(&act.sa_mask);

  ret = sigaction(SIGUSR1, &act, &oact);
  ASSERT(ret == OK);

  ret = sigaction(SIGUSR1, NULL, &query);
  ASSERT(ret == OK);

  if (sigismember(&query.sa_mask, SIGKILL) ||
      sigismember(&query.sa_mask, SIGSTOP))
    {
      printf("sigprocmask_test: ERROR the sa_mask of the action has "
             "SIGKILL or SIGSTOP\n");
      ASSERT(false);
    }

  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  ret = sigprocmask(SIG_UNBLOCK, &set, &oset);
  ASSERT(ret == OK);

  g_killstop_blocked = -1;
  ret = raise(SIGUSR1);
  ASSERT(ret == OK);

  sigprocmask(SIG_SETMASK, &oset, NULL);
  sigaction(SIGUSR1, &oact, NULL);

  if (g_killstop_blocked != 0)
    {
      printf("sigprocmask_test: ERROR in a handler with a full sa_mask "
             "SIGKILL or SIGSTOP is blocked (%d)\n", g_killstop_blocked);
      ASSERT(false);
    }
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void sigprocmask_test(void)
{
  sigset_t saved;
  sigset_t currmask;
  sigset_t newmask;
  int ret;
  int i;

  /* Save the current sigprocmask */

  ret = sigprocmask(SIG_SETMASK, NULL, &saved);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout;
    }

  /* Set the mask to all zeroes */

  ret = sigemptyset(&newmask);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigemptyset failed: %d\n", errcode);
      ASSERT(false);
      goto errout;
    }

  ret = sigprocmask(SIG_SETMASK, &newmask, NULL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  /* Set a few signals */

  for (i = 0; i < NSIGNALS; i++)
    {
      int signo = g_some_signals[i];

      /* SIGKILL and SIGSTOP should not be added to signal mask */

      if (signo != SIGKILL && signo != SIGSTOP)
        {
          ret = sigaddset(&newmask, signo);
          if (ret != OK)
            {
              int errcode = errno;

              printf("sigprocmask_test: ERROR sigaddset failed: %d\n",
                errcode);
              ASSERT(false);
              goto errout_with_mask;
            }
        }

      ret = sighold(signo);
      if (ret != OK)
        {
          int errcode = errno;

          printf("sigprocmask_test: ERROR sighold failed: %d\n", errcode);
          ASSERT(false);
          goto errout_with_mask;
        }
    }

  /* Now get the modified mask */

  ret = sigprocmask(SIG_SETMASK, NULL, &currmask);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  /* It should be the same as newmask */

  if (memcmp(&currmask, &newmask, sizeof(sigset_t)) != 0)
    {
      printf("sigprocmask_test: ERROR unexpected sigprocmask\n");
      ASSERT(false);
      goto errout_with_mask;
    }

  /* Set the mask to all ones */

  ret = sigfillset(&newmask);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigfillset failed: %d\n", errcode);
      ASSERT(false);
      goto errout;
    }

  ret = sigprocmask(SIG_SETMASK, &newmask, NULL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  /* Release a few signals */

  for (i = 0; i < NSIGNALS; i++)
    {
      int signo = g_some_signals[i];

      ret = sigdelset(&newmask, signo);
      if (ret != OK)
        {
          int errcode = errno;

          printf("sigprocmask_test: ERROR sigdelset failed: %d\n", errcode);
          ASSERT(false);
          goto errout_with_mask;
        }

      ret = sigrelse(signo);
      if (ret != OK)
        {
          int errcode = errno;

          printf("sigprocmask_test: ERROR sigrelse failed: %d\n", errcode);
          ASSERT(false);
          goto errout_with_mask;
        }
    }

  /* Now get the modified mask */

  ret = sigprocmask(SIG_SETMASK, NULL, &currmask);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  /* SIGKILL and SIGSTOP should never be added to signal mask,
   * so delete them from newmask before comparing.
   */

  ret = sigdelset(&newmask, SIGKILL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  ret = sigdelset(&newmask, SIGSTOP);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  ret = sigdelset(&currmask, SIGKILL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  ret = sigdelset(&currmask, SIGSTOP);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout_with_mask;
    }

  /* It should be the same as newmask */

  if (memcmp(&currmask, &newmask, sizeof(sigset_t)) != 0)
    {
      printf("sigprocmask_test: ERROR unexpected sigprocmask\n");
      ASSERT(false);
      goto errout_with_mask;
    }

  ret = sigprocmask(SIG_SETMASK, &saved, NULL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout;
    }

#ifdef CONFIG_ENABLE_ALL_SIGNALS
  killstop_test();
#endif

  printf("sigprocmask_test: SUCCESS\n");
  FFLUSH();
  return;

errout_with_mask:
  ret = sigprocmask(SIG_SETMASK, &saved, NULL);
  if (ret != OK)
    {
      int errcode = errno;

      printf("sigprocmask_test: ERROR sigprocmask failed: %d\n", errcode);
      ASSERT(false);
      goto errout;
    }

errout:
  printf("sigprocmask_test: Aborting\n");
  FFLUSH();
}
