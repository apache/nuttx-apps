/****************************************************************************
 * apps/testing/sched/sigdflign/sigdflign_main.c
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

/* A test of signals at SIG_DFL whose default action is to ignore them
 * (SIGCONT when the process is not stopped, SIGURG, SIGCHLD).  POSIX
 * ignores such a signal as with SIG_IGN: when it is not blocked, it is
 * discarded, it does not end nanosleep() and it does not become pending.
 * When it is blocked, it stays pending and sigtimedwait() takes it.
 * sigaction() with SIG_DFL discards it when it is pending.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/param.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME          "sigdflign"

/* The period of the timers, in nanoseconds */

#define PERIOD_NS     10000000

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Print the result of a check; return 1 if it failed */

static int result(FAR const char *name, bool ok, FAR const char *fmt,
                  int a, int b, int c)
{
  printf(NAME ": %-12s ", name);
  printf(fmt, a, b, c);
  printf(" %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

static void catcher(int signo)
{
}

static long long now_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000ll + ts.tv_nsec / 1000000;
}

static int setaction(int signo, CODE void (*handler)(int))
{
  struct sigaction sa;

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = handler;
  sigemptyset(&sa.sa_mask);
  return sigaction(signo, &sa, NULL);
}

static void setmask(int how, int signo)
{
  sigset_t set;

  sigemptyset(&set);
  sigaddset(&set, signo);
  sigprocmask(how, &set, NULL);
}

static bool ispending(int signo)
{
  sigset_t set;

  sigemptyset(&set);
  sigpending(&set);
  return sigismember(&set, signo) == 1;
}

/* Take a pending signo, if there is one */

static int take(int signo, FAR siginfo_t *info, int ms)
{
  struct timespec ts;
  sigset_t set;

  sigemptyset(&set);
  sigaddset(&set, signo);
  ts.tv_sec  = ms / 1000;
  ts.tv_nsec = (ms % 1000) * 1000000l;
  memset(info, 0, sizeof(*info));
  return sigtimedwait(&set, info, &ts);
}

/* A timer that sends signo after value ns, then each interval ns */

static int timer_start(FAR timer_t *timerid, int signo, long value,
                       long interval)
{
  struct itimerspec its;
  struct sigevent ev;

  memset(&ev, 0, sizeof(ev));
  ev.sigev_notify = SIGEV_SIGNAL;
  ev.sigev_signo  = signo;
  if (timer_create(CLOCK_MONOTONIC, &ev, timerid) != 0)
    {
      return -1;
    }

  memset(&its, 0, sizeof(its));
  its.it_value.tv_nsec    = value;
  its.it_interval.tv_nsec = interval;
  if (timer_settime(*timerid, 0, &its, NULL) != 0)
    {
      timer_delete(*timerid);
      return -1;
    }

  return 0;
}

/* signo at SIG_DFL, not blocked: a periodic timer sends it, and one
 * nanosleep() of 200 ms does not end early.  Nothing is pending after.
 */

static int test_sleep(FAR const char *name, int signo)
{
  struct timespec ts;
  long long t0;
  timer_t timerid;
  int ms;
  int ret;
  int err;

  setaction(signo, SIG_DFL);
  setmask(SIG_UNBLOCK, signo);
  if (timer_start(&timerid, signo, PERIOD_NS, PERIOD_NS) < 0)
    {
      return result(name, false, "timer errno %d%c%c", errno, ' ', ' ');
    }

  ts.tv_sec  = 0;
  ts.tv_nsec = 200000000;
  t0  = now_ms();
  ret = nanosleep(&ts, NULL);
  err = ret < 0 ? errno : 0;
  ms  = now_ms() - t0;
  timer_delete(timerid);

  return result(name, ret == 0 && ms >= 200 && !ispending(signo),
                "nanosleep() %d errno %d after %d ms", ret, err, ms);
}

/* signo at SIG_DFL: kill() of a signal that is not blocked leaves nothing
 * pending; a blocked one stays pending, and sigtimedwait() takes it.
 */

static int test_kill(FAR const char *name, int signo)
{
  siginfo_t info;
  bool pend1;
  bool pend2;
  int ret;

  setaction(signo, SIG_DFL);
  setmask(SIG_UNBLOCK, signo);
  kill(getpid(), signo);
  pend1 = ispending(signo);

  setmask(SIG_BLOCK, signo);
  kill(getpid(), signo);
  pend2 = ispending(signo);
  ret = take(signo, &info, 1000);
  setmask(SIG_UNBLOCK, signo);

  return result(name, !pend1 && pend2 && ret == signo &&
                info.si_code == SI_USER, "pending %d/%d, sigtimedwait() %d",
                pend1, pend2, ret);
}

/* SIGCONT at SIG_DFL, blocked: sigtimedwait() takes the signal of a
 * timer.
 */

static int test_accept(void)
{
  siginfo_t info;
  timer_t timerid;
  int ret;

  setaction(SIGCONT, SIG_DFL);
  setmask(SIG_BLOCK, SIGCONT);
  if (timer_start(&timerid, SIGCONT, PERIOD_NS, 0) < 0)
    {
      setmask(SIG_UNBLOCK, SIGCONT);
      return result("accept", false, "timer errno %d%c%c", errno, ' ', ' ');
    }

  ret = take(SIGCONT, &info, 1000);
  timer_delete(timerid);
  setmask(SIG_UNBLOCK, SIGCONT);

  return result("accept", ret == SIGCONT && info.si_code == SI_TIMER,
                "sigtimedwait() %d si_code %d (SI_TIMER %d)", ret,
                info.si_code, SI_TIMER);
}

/* A blocked, pending signal with a handler, then sigaction() with SIG_DFL:
 * SIGCONT, SIGURG and SIGCHLD are discarded.  SIGTERM, whose default
 * action ends the process, stays pending.
 */

static int test_dflpend(void)
{
  static const int ign[] =
  {
    SIGCONT, SIGURG, SIGCHLD
  };

  int n = nitems(ign);
  int npend = 0;
  int nleft = 0;
  int fails;
  int i;
#if defined(CONFIG_SIG_DEFAULT) && defined(CONFIG_SIG_SIGKILL_ACTION)
  siginfo_t info;
  bool term;
#endif

  for (i = 0; i < n; i++)
    {
      setaction(ign[i], catcher);
      setmask(SIG_BLOCK, ign[i]);
      kill(getpid(), ign[i]);
      npend += ispending(ign[i]);
      setaction(ign[i], SIG_DFL);
      nleft += ispending(ign[i]);
      setmask(SIG_UNBLOCK, ign[i]);
    }

  fails = result("dflpend", npend == n && nleft == 0,
                 "pending %d of %d before SIG_DFL, %d after", npend, n,
                 nleft);

#if defined(CONFIG_SIG_DEFAULT) && defined(CONFIG_SIG_SIGKILL_ACTION)
  setaction(SIGTERM, catcher);
  setmask(SIG_BLOCK, SIGTERM);
  kill(getpid(), SIGTERM);
  setaction(SIGTERM, SIG_DFL);
  term = ispending(SIGTERM);
  i = take(SIGTERM, &info, 0);

  /* Never unblock a pending SIGTERM at SIG_DFL: SIG_IGN discards it */

  setaction(SIGTERM, SIG_IGN);
  setmask(SIG_UNBLOCK, SIGTERM);
  setaction(SIGTERM, SIG_DFL);

  fails += result("dflpend-term", term && i == SIGTERM,
                  "pending %d, sigtimedwait() %d%c", term, i, ' ');
#endif

  return fails;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int fails = 0;

  fails += test_sleep("sleep-cont", SIGCONT);
  fails += test_sleep("sleep-urg", SIGURG);
  fails += test_kill("kill-cont", SIGCONT);
  fails += test_kill("kill-urg", SIGURG);
  fails += test_accept();
  fails += test_dflpend();

  printf(NAME ": %s (%d failed)\n", fails == 0 ? "PASS" : "FAIL", fails);
  return fails == 0 ? 0 : 1;
}
