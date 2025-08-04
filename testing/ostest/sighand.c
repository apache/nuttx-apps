/****************************************************************************
 * apps/testing/ostest/sighand.c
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
#include <sys/types.h>
#include <unistd.h>

#include <nuttx/signal.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define WAKEUP_SIGNAL   SIGRTMIN
#define SIGVALUE_INT    42
#define SIGPRIO_TRIGGER SIGUSR1
#define SIGPRIO_HIGH    SIGRTMIN
#define SIGPRIO_MID     (SIGRTMIN + 1)
#define SIGPRIO_LOW     SIGRTMAX
#define SIGPRIO_COUNT   5
#define NODEFER_SIGNAL  SIGUSR1
#define NODEFER_MASKED  SIGUSR2

/****************************************************************************
 * Private Data
 ****************************************************************************/

static DEFINE_PER_CPU_BSS_BMP(sem_t, sem1);
#define sem1 this_cpu_var_bmp(sem1)
static DEFINE_PER_CPU_BSS_BMP(sem_t, sem2);
#define sem2 this_cpu_var_bmp(sem2)
static bool sigreceived = false;
static DEFINE_PER_CPU_BSS_BMP(bool, thread1exited);
#define thread1exited this_cpu_var_bmp(thread1exited)
static volatile int g_lockcount;
static volatile int g_prio_count;
static volatile int g_prio_signo[SIGPRIO_COUNT];
static volatile int g_prio_val[SIGPRIO_COUNT];

#ifdef CONFIG_TESTING_OSTEST_SA_NODEFER
static volatile int g_nodefer_self;
static volatile int g_nodefer_masked;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef CONFIG_SCHED_HAVE_PARENT
static void death_of_child(int signo, siginfo_t *info, void *ucontext)
{
  /* Use of printf in a signal handler is NOT safe! It can cause deadlocks!
   * Also, signals are not queued by NuttX.  As a consequence, some
   * notifications will get lost (or the info data can be overwrittedn)!
   * Because POSIX  does not require signals to be queued, I do not think
   * that this is a bug (the overwriting is a bug, however).
   */

  if (info)
    {
      printf("death_of_child: PID %d received signal=%d code=%d "
             "errno=%d pid=%d status=%d\n",
             getpid(), signo, info->si_code, info->si_errno,
             info->si_pid, info->si_status);
    }
  else
    {
      printf("death_of_child: PID %d received signal=%d (no info?)\n",
             getpid(), signo);
    }
}
#endif

static void wakeup_action(int signo, siginfo_t *info, void *ucontext)
{
  sigset_t oldset;
  sigset_t allsigs;
  int status;

  /* Use of printf in a signal handler is NOT safe! It can cause deadlocks! */

  sigreceived = true;

  /* Check signo */

  if (signo != WAKEUP_SIGNAL)
    {
      ASSERT(false);
    }

  /* Check siginfo */

  if (info->si_value.sival_int != SIGVALUE_INT)
    {
      ASSERT(false);
    }

  if (info->si_signo != WAKEUP_SIGNAL)
    {
      ASSERT(false);
    }

  /* Check sigprocmask.  SIGKILL and SIGSTOP cannot be blocked (POSIX), so
   * they are not part of the mask: do not compare them.
   */

  sigfillset(&allsigs);
  status = sigprocmask(SIG_SETMASK, NULL, &oldset);
  if (status != OK)
    {
      ASSERT(false);
    }

  sigdelset(&allsigs, SIGKILL);
  sigdelset(&allsigs, SIGSTOP);
  sigdelset(&oldset, SIGKILL);
  sigdelset(&oldset, SIGSTOP);

  if (!sigset_isequal(&oldset, &allsigs))
    {
      ASSERT(false);
    }
}

static FAR void *waiter_main(FAR void *arg)
{
  sigset_t set;
  struct sigaction act;
  struct sigaction oact;
  int status;

  printf("waiter_main: Waiter started\n");

  printf("waiter_main: Unmasking signal %d\n" , WAKEUP_SIGNAL);
  sigemptyset(&set);
  sigaddset(&set, WAKEUP_SIGNAL);
  status = sigprocmask(SIG_UNBLOCK, &set, NULL);
  if (status != OK)
    {
      printf("waiter_main: ERROR sigprocmask failed, status=%d\n",
              status);
      ASSERT(false);
    }

  printf("waiter_main: Registering signal handler\n");
  act.sa_sigaction = wakeup_action;
  act.sa_flags  = SA_SIGINFO;

  sigfillset(&act.sa_mask);
  sigdelset(&act.sa_mask, WAKEUP_SIGNAL);

  status = sigaction(WAKEUP_SIGNAL, &act, &oact);
  if (status != OK)
    {
      printf("waiter_main: ERROR sigaction failed, status=%d\n" , status);
      ASSERT(false);
    }

#ifndef SDCC
  printf("waiter_main: oact.sigaction=%p oact.sa_flags=%x "
         "oact.sa_mask=" SIGSET_FMT "\n",
          oact.sa_sigaction, oact.sa_flags, SIGSET_ELEM(&oact.sa_mask));
#endif

  /* Take the semaphore */

  printf("waiter_main: Waiting on semaphore\n");
  FFLUSH();

  status = sem_wait(&sem1);
  if (status != 0)
    {
      int error = errno;

      if (error == EINTR)
        {
          printf("waiter_main: sem_wait() successfully interrupted by "
                 "signal\n");
        }
      else
        {
          printf("waiter_main: ERROR sem_wait failed, errno=%d\n" , error);
          ASSERT(false);
        }
    }
  else
    {
      printf("waiter_main: ERROR awakened with no error!\n");
      ASSERT(false);
    }

  /* Detach the signal handler */

  act.sa_handler = SIG_DFL;
  sigaction(WAKEUP_SIGNAL, &act, &oact);

  printf("waiter_main: done\n");
  FFLUSH();

  thread1exited = true;

  /* Wakeup main thread */

  sem_post(&sem2);

  return 0;
}

static void sigprio_record_action(int signo, FAR siginfo_t *info,
                                  FAR void *ucontext)
{
  int idx = g_prio_count;

  if (idx < SIGPRIO_COUNT)
    {
      g_prio_signo[idx] = signo;
      g_prio_val[idx] = info ? info->si_value.sival_int : -1;
      g_prio_count = idx + 1;
    }
}

static void sigprio_trigger_action(int signo, FAR siginfo_t *info,
                                   FAR void *ucontext)
{
  static const int send_signo[SIGPRIO_COUNT] =
    {
      SIGPRIO_LOW,
      SIGPRIO_MID,
      SIGPRIO_HIGH,
      SIGPRIO_HIGH,
      SIGPRIO_LOW
    };

  static const int send_val[SIGPRIO_COUNT] =
    {
      1, 2, 3, 4, 5
    };

  union sigval val;
  pid_t pid = getpid();
  int i;

  /* Queue RT signals out of priority order while this handler is active
   * so they accumulate in sigpendactionq.
   */

  for (i = 0; i < SIGPRIO_COUNT; i++)
    {
      val.sival_int = send_val[i];
      sigqueue(pid, send_signo[i], val);
    }
}

static void sigprio_test(void)
{
  static const int exp_signo[SIGPRIO_COUNT] =
    {
      SIGPRIO_HIGH,
      SIGPRIO_HIGH,
      SIGPRIO_MID,
      SIGPRIO_LOW,
      SIGPRIO_LOW
    };

  static const int exp_val[SIGPRIO_COUNT] =
    {
      3, 4, 2, 1, 5
    };

  static const int wait_signo[SIGPRIO_COUNT] =
    {
      SIGPRIO_LOW,
      SIGPRIO_MID,
      SIGPRIO_HIGH,
      SIGPRIO_HIGH,
      SIGPRIO_LOW
    };

  struct sigaction act;
  struct sigaction oact_trig;
  struct sigaction oact_high;
  struct sigaction oact_mid;
  struct sigaction oact_low;
  struct timespec ts;
  siginfo_t info;
  union sigval val;
  sigset_t oset;
  sigset_t set;
  int status;
  int i;

  printf("sigprio_test: Testing RT signal prioritization\n");

  g_prio_count = 0;
  for (i = 0; i < SIGPRIO_COUNT; i++)
    {
      g_prio_signo[i] = 0;
      g_prio_val[i] = 0;
    }

  /* Unblock trigger and RT signals */

  sigemptyset(&set);
  sigaddset(&set, SIGPRIO_TRIGGER);
  sigaddset(&set, SIGPRIO_HIGH);
  sigaddset(&set, SIGPRIO_MID);
  sigaddset(&set, SIGPRIO_LOW);
  status = sigprocmask(SIG_UNBLOCK, &set, &oset);
  ASSERT(status == OK);

  /* Install handlers with empty sa_mask */

  act.sa_flags = SA_SIGINFO;
  sigemptyset(&act.sa_mask);

  act.sa_sigaction = sigprio_trigger_action;
  status = sigaction(SIGPRIO_TRIGGER, &act, &oact_trig);
  ASSERT(status == OK);

  act.sa_sigaction = sigprio_record_action;
  status = sigaction(SIGPRIO_HIGH, &act, &oact_high);
  ASSERT(status == OK);
  status = sigaction(SIGPRIO_MID, &act, &oact_mid);
  ASSERT(status == OK);
  status = sigaction(SIGPRIO_LOW, &act, &oact_low);
  ASSERT(status == OK);

  /* Trigger queued signal actions via sigpendactionq */

  status = kill(getpid(), SIGPRIO_TRIGGER);
  ASSERT(status == OK);

  if (g_prio_count != SIGPRIO_COUNT)
    {
      printf("sigprio_test: ERROR expected %d signals, got %d\n",
             SIGPRIO_COUNT, g_prio_count);
      ASSERT(false);
    }

  for (i = 0; i < SIGPRIO_COUNT; i++)
    {
      if (g_prio_signo[i] != exp_signo[i] || g_prio_val[i] != exp_val[i])
        {
          printf("sigprio_test: ERROR sigpendactionq[%d] got (%d,%d), "
                 "expected (%d,%d)\n",
                 i, g_prio_signo[i], g_prio_val[i],
                 exp_signo[i], exp_val[i]);
          ASSERT(false);
        }
    }

  /* Test blocked pending RT signals in tg_sigpendingq via sigtimedwait */

  sigemptyset(&set);
  sigaddset(&set, SIGPRIO_HIGH);
  sigaddset(&set, SIGPRIO_MID);
  sigaddset(&set, SIGPRIO_LOW);
  status = sigprocmask(SIG_BLOCK, &set, NULL);
  ASSERT(status == OK);

  for (i = 0; i < SIGPRIO_COUNT; i++)
    {
      val.sival_int = i + 1;
      status = sigqueue(getpid(), wait_signo[i], val);
      ASSERT(status == OK);
    }

  ts.tv_sec = 0;
  ts.tv_nsec = 0;
  for (i = 0; i < SIGPRIO_COUNT; i++)
    {
      status = sigtimedwait(&set, &info, &ts);
      if (status != exp_signo[i] || info.si_value.sival_int != exp_val[i])
        {
          printf("sigprio_test: ERROR sigtimedwait[%d] got (%d,%d), "
                 "expected (%d,%d)\n",
                 i, status, info.si_value.sival_int,
                 exp_signo[i], exp_val[i]);
          ASSERT(false);
        }
    }

  /* Restore signal actions and mask */

  sigaction(SIGPRIO_LOW, &oact_low, NULL);
  sigaction(SIGPRIO_MID, &oact_mid, NULL);
  sigaction(SIGPRIO_HIGH, &oact_high, NULL);
  sigaction(SIGPRIO_TRIGGER, &oact_trig, NULL);
  sigprocmask(SIG_SETMASK, &oset, NULL);

  printf("sigprio_test: done\n");
}

static void lockcount_action(int signo)
{
  g_lockcount = sched_lockcount();
}

static void lockcount_check(FAR const char *name)
{
  if (g_lockcount != 0)
    {
      printf("lockcount_test: ERROR %s: the lock count of the scheduler is "
             "%d in the handler\n", name, g_lockcount);
      ASSERT(false);
    }
}

/* A signal handler must not run with the scheduler locked */

static void lockcount_test(void)
{
  struct sigaction act;
  struct sigaction oact;
  sigset_t oset;
  sigset_t set;
  int status;

  printf("lockcount_test: Testing the scheduler lock in a handler\n");

  act.sa_handler = lockcount_action;
  act.sa_flags   = 0;
  sigemptyset(&act.sa_mask);
  status = sigaction(SIGUSR1, &act, &oact);
  ASSERT(status == OK);

  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  status = sigprocmask(SIG_UNBLOCK, &set, &oset);
  ASSERT(status == OK);

  /* The handler runs before raise() returns */

  g_lockcount = -1;
  status = raise(SIGUSR1);
  ASSERT(status == OK);
  lockcount_check("raise()");

  /* The handler runs when sigprocmask() unblocks the signal */

  status = sigprocmask(SIG_BLOCK, &set, NULL);
  ASSERT(status == OK);

  g_lockcount = -1;
  status = raise(SIGUSR1);
  ASSERT(status == OK);
  status = sigprocmask(SIG_UNBLOCK, &set, NULL);
  ASSERT(status == OK);
  lockcount_check("sigprocmask()");

  sigaction(SIGUSR1, &oact, NULL);
  sigprocmask(SIG_SETMASK, &oset, NULL);
  printf("lockcount_test: done\n");
}

#ifdef CONFIG_TESTING_OSTEST_SA_NODEFER
static void nodefer_action(int signo)
{
  sigset_t set;

  /* Record which signals are blocked while the handler runs */

  if (sigprocmask(SIG_SETMASK, NULL, &set) == OK)
    {
      g_nodefer_self   = sigismember(&set, signo);
      g_nodefer_masked = sigismember(&set, NODEFER_MASKED);
    }
}

static void nodefer_check(int flags, int self)
{
  struct sigaction act;
  struct sigaction oact;
  int status;

  act.sa_handler = nodefer_action;
  act.sa_flags   = flags;
  sigemptyset(&act.sa_mask);
  sigaddset(&act.sa_mask, NODEFER_MASKED);

  status = sigaction(NODEFER_SIGNAL, &act, &oact);
  ASSERT(status == OK);

  g_nodefer_self   = -1;
  g_nodefer_masked = -1;

  status = raise(NODEFER_SIGNAL);
  ASSERT(status == OK);

  sigaction(NODEFER_SIGNAL, &oact, NULL);

  /* The handler blocks the signals of sa_mask, and its own signal only
   * without SA_NODEFER.
   */

  if (g_nodefer_self != self || g_nodefer_masked != 1)
    {
      printf("nodefer_test: ERROR sa_flags=%x: in the handler signal %d "
             "blocked=%d (expected %d), signal %d blocked=%d (expected 1)\n",
             flags, NODEFER_SIGNAL, g_nodefer_self, self,
             NODEFER_MASKED, g_nodefer_masked);
      ASSERT(false);
    }
}

static void nodefer_test(void)
{
  sigset_t oset;
  sigset_t set;
  int status;

  printf("nodefer_test: Testing the signal mask of a handler\n");

  sigemptyset(&set);
  sigaddset(&set, NODEFER_SIGNAL);
  status = sigprocmask(SIG_UNBLOCK, &set, &oset);
  ASSERT(status == OK);

  nodefer_check(0, 1);
  nodefer_check(SA_NODEFER, 0);

  sigprocmask(SIG_SETMASK, &oset, NULL);
  printf("nodefer_test: done\n");
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void sighand_test(void)
{
#ifdef CONFIG_SCHED_HAVE_PARENT
  struct sigaction act;
  struct sigaction oact;
#endif
  struct sched_param param;
  pthread_attr_t attr;
  union sigval sigvalue;
  pid_t waiterpid;
  sigset_t oset;
  sigset_t set;
  int status;

  printf("sighand_test: Initializing semaphore to 0\n");
  sem_init(&sem1, 0, 0);
  sem_init(&sem2, 0, 0);

#ifdef CONFIG_SCHED_HAVE_PARENT
  printf("sighand_test: Unmasking SIGCHLD\n");

  sigemptyset(&set);
  sigaddset(&set, SIGCHLD);
  status = sigprocmask(SIG_UNBLOCK, &set, NULL);
  if (status != OK)
    {
      printf("sighand_test: ERROR sigprocmask failed, status=%d\n",
              status);
      ASSERT(false);
    }

  printf("sighand_test: Registering SIGCHLD handler\n");
  act.sa_sigaction = death_of_child;
  act.sa_flags  = SA_SIGINFO;

  sigfillset(&act.sa_mask);
  sigdelset(&act.sa_mask, SIGCHLD);

  status = sigaction(SIGCHLD, &act, &oact);
  if (status != OK)
    {
      printf("waiter_main: ERROR sigaction failed, status=%d\n" , status);
      ASSERT(false);
    }
#endif

  /* Start waiter thread  */

  sigemptyset(&set);
  sigaddset(&set, WAKEUP_SIGNAL);
  status = sigprocmask(SIG_BLOCK, &set, &oset);
  if (status != OK)
    {
      printf("sighand_test: ERROR sigprocmask failed, status=%d\n",
              status);
      ASSERT(false);
    }

  printf("sighand_test: Starting waiter task\n");
  status = sched_getparam (0, &param);
  if (status != OK)
    {
      printf("sighand_test: ERROR sched_getparam() failed\n");
      ASSERT(false);
      param.sched_priority = PTHREAD_DEFAULT_PRIORITY;
    }

  pthread_attr_init(&attr);
  pthread_attr_setschedparam(&attr, &param);
  pthread_attr_setstacksize(&attr, STACKSIZE);
  status = pthread_create(&waiterpid, &attr, waiter_main, NULL);
  if (status != 0)
    {
      printf("sighand_test: ERROR failed to start waiter_main\n");
      ASSERT(false);
    }
  else
    {
      printf("sighand_test: Started waiter_main pid=%d\n", waiterpid);
    }

  /* Wait a bit */

  FFLUSH();
  usleep(20 * 1000);

  /* Then signal the waiter thread. */

  printf("sighand_test: Signaling pid=%d with signo=%d sigvalue=%d\n",
         waiterpid, WAKEUP_SIGNAL, SIGVALUE_INT);

  sigvalue.sival_int = SIGVALUE_INT;
  status = sigqueue(waiterpid, WAKEUP_SIGNAL, sigvalue);
  if (status != OK)
    {
      printf("sighand_test: ERROR sigqueue failed\n");
      ASSERT(false);
      pthread_cancel(waiterpid);
    }

  /* Wait until the waiter is done, resuming if a signal interrupts it. */

  FFLUSH();
  do
    {
      status = sem_wait(&sem2);
    }
  while (status != 0 && errno == EINTR);

  /* Then check the result */

  if (!thread1exited)
    {
      printf("sighand_test: ERROR waiter task did not exit\n");
      ASSERT(false);
    }

  if (!sigreceived)
    {
      printf("sighand_test: ERROR signal handler did not run\n");
      ASSERT(false);
    }

  /* Detach the signal handler */

#ifdef CONFIG_SCHED_HAVE_PARENT
  act.sa_handler = SIG_DFL;
  sigaction(SIGCHLD, &act, &oact);
#endif

  printf("sighand_test: done\n");
  sigprocmask(SIG_SETMASK, &oset, NULL);
  FFLUSH();
  sem_destroy(&sem2);
  sem_destroy(&sem1);

  sigprio_test();
  lockcount_test();

#ifdef CONFIG_TESTING_OSTEST_SA_NODEFER
  nodefer_test();
#endif
}
