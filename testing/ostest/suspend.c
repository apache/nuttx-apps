/****************************************************************************
 * apps/testing/ostest/suspend.c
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
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ostest.h"

/* REVISIT: This could be implemented for CONFIG_BUILD_KERNEL as well, by
 * starting a new process instead of using task_create()
 */

#ifndef CONFIG_BUILD_KERNEL

/****************************************************************************
 * Public Functions
 ****************************************************************************/

static int victim_main(int argc, char *argv[])
{
  FAR sem_t *sem = (FAR sem_t *)(uintptr_t)strtoul(argv[2], NULL, 16);

  printf("victim_main: Victim started\n");
  sem_post(sem);

  /* Don't call printf here, to avoid hold uart sem during STOP */

  for (; ; )
    {
      sleep(3);
    }

  return 0; /* Won't get here */
}

void suspend_test(void)
{
  struct sched_param param;
  pid_t victim;
#ifdef CONFIG_SCHED_WAITPID
  int status;
#endif
  FAR char *argv[3];
  FAR char arg1[32];
  sem_t sem;
  int ret;

  /* Start victim thread  */

  printf("suspend_test: Starting victim task\n");
  ret = sched_getparam (0, &param);
  if (ret < 0)
    {
      printf("suspend_test: ERROR sched_getparam() failed\n");
      ASSERT(false);
      param.sched_priority = PTHREAD_DEFAULT_PRIORITY;
    }

  sem_init(&sem, 0, 0);
  snprintf(arg1, sizeof(arg1), "%p", &sem);
  argv[0] = "victim";
  argv[1] = arg1;
  argv[2] = NULL;
  victim = task_create("victim", param.sched_priority,
                           STACKSIZE, victim_main, argv);
  if (victim == ERROR)
    {
      printf("suspend_test: ERROR failed to start victim_main\n");
      ASSERT(false);
    }
  else
    {
      printf("suspend_test: Started victim_main pid=%d\n", victim);
    }

  /* Wait a bit */

  printf("suspend_test:  Is the victim saying anything?\n");
  FFLUSH();
  sem_wait(&sem);

  /* Then signal the victim thread. */

  printf("suspend_test: Signaling pid=%d with SIGSTOP\n", victim);
  ret = kill(victim, SIGSTOP);
  if (ret < 0)
    {
      printf("suspend_test: ERROR kill() failed\n");
      ASSERT(false);
    }

  printf("suspend_test:  Is the victim still jabbering?\n");
  FFLUSH();
  usleep(10 * 1000);

  printf("suspend_test: Signaling pid=%d with SIGCONT\n", victim);
  ret = kill(victim, SIGCONT);
  if (ret < 0)
    {
      printf("suspend_test: ERROR kill() failed\n");
      ASSERT(false);
    }

  printf("suspend_test:  The victim should continue the rant.\n");
  FFLUSH();
  usleep(10 * 1000);

  printf("suspend_test: Signaling pid=%d with SIGKILL\n", victim);
  ret = kill(victim, SIGKILL);
  if (ret < 0)
    {
      printf("suspend_test: ERROR kill() failed\n");
      ASSERT(false);
    }

  FFLUSH();

#ifdef CONFIG_SCHED_WAITPID
  ret = waitpid(victim, &status, 0);
  if (ret < 0)
    {
      printf("suspend_test: ERROR waitpid() failed\n");
      ASSERT(false);
    }
  else if (WIFEXITED(status))
    {
      printf("suspend_test: Victim exited with status=%d\n",
             WEXITSTATUS(status));
    }
  else if (WIFSIGNALED(status))
    {
      printf("suspend_test: Victim killed by signal %d\n",
             WTERMSIG(status));
    }
  else
    {
      printf("suspend_test: Victim exited abnormally\n");
      ASSERT(false);
    }
#else
  sleep(1); /* Wait for the task to exit */
#endif
  ret = kill(victim, 0);
  if (ret >= 0)
    {
      printf("suspend_test: ERROR kill() on the dead victim succeeded!\n");
      ASSERT(false);
    }

  sem_destroy(&sem);
  printf("suspend_test: done\n");
  FFLUSH();
}
#endif /* !CONFIG_BUILD_KERNEL */
