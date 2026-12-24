/****************************************************************************
 * apps/testing/ostest/sigkill.c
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

#include <sys/types.h>
#include <sys/wait.h>
#include <assert.h>
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ostest.h"

/* A kernel build needs fork() to start the victim */

#if !defined(CONFIG_BUILD_KERNEL) || defined(CONFIG_ARCH_HAVE_FORK)

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The time that the test waits for the victim, in units of 10 ms */

#define SIGKILL_WAIT 100

/****************************************************************************
 * Private Data
 ****************************************************************************/

#ifndef CONFIG_BUILD_KERNEL
static volatile sig_atomic_t g_inhandler;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void wait_handler(int signo)
{
#ifndef CONFIG_BUILD_KERNEL
  g_inhandler = 1;
#endif

  for (; ; )
    {
      sleep(1);
    }
}

static int victim_main(int argc, FAR char *argv[])
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = wait_handler;
  sigemptyset(&act.sa_mask);
  sigaction(SIGUSR1, &act, NULL);

  raise(SIGUSR1);
  return 0; /* Won't get here */
}

static bool victim_ended(pid_t victim)
{
#ifdef CONFIG_SCHED_CHILD_STATUS
  /* kill() finds the victim until waitpid() releases its exit status */

  return waitpid(victim, NULL, WNOHANG) != 0;
#else
  return kill(victim, 0) < 0;
#endif
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: sigkill_test
 *
 * Description:
 *   SIGKILL must end a process that waits in its signal handler.
 *
 ****************************************************************************/

void sigkill_test(void)
{
#ifndef CONFIG_BUILD_KERNEL
  struct sched_param param;
#endif
  pid_t victim;
  int i;

  printf("sigkill_test: Starting the victim\n");
  FFLUSH();

#ifdef CONFIG_BUILD_KERNEL
  victim = fork();
  if (victim == 0)
    {
      _exit(victim_main(0, NULL));
    }
#else
  sched_getparam(0, &param);
  g_inhandler = 0;
  victim = task_create("victim", param.sched_priority, STACKSIZE,
                       victim_main, NULL);
#endif

  if (victim < 0)
    {
      printf("sigkill_test: ERROR failed to start the victim: %d\n", errno);
      ASSERT(false);
      return;
    }

  /* Let the victim enter its handler */

  usleep(100 * 1000);

#ifndef CONFIG_BUILD_KERNEL
  if (!g_inhandler)
    {
      printf("sigkill_test: ERROR the handler did not run\n");
      ASSERT(false);
    }
#endif

  if (kill(victim, SIGKILL) < 0)
    {
      printf("sigkill_test: ERROR kill() failed: %d\n", errno);
      ASSERT(false);
    }

  for (i = 0; i < SIGKILL_WAIT && !victim_ended(victim); i++)
    {
      usleep(10 * 1000);
    }

  if (i >= SIGKILL_WAIT)
    {
      printf("sigkill_test: ERROR SIGKILL did not end the victim\n");
      ASSERT(false);
      return;
    }

  printf("sigkill_test: done\n");
  FFLUSH();
}

#endif /* !CONFIG_BUILD_KERNEL || CONFIG_ARCH_HAVE_FORK */
