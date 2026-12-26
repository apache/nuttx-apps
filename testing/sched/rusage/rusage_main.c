/****************************************************************************
 * apps/testing/sched/rusage/rusage_main.c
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

/* A test of the resource use that getrusage(), wait4() and wait3() give.
 * RUSAGE_SELF is the CPU time of all threads of the process, also of the
 * threads that ended.  RUSAGE_CHILDREN is the sum over the children that
 * ended and that were waited for, with their own waited-for children.
 * wait4() and wait3() give the use of the reaped child alone, with its
 * waited-for children.  NuttX does not count the system time apart: all of
 * the CPU time is in ru_utime, and ru_stime is 0.  ru_maxrss is in KiB.
 *
 * Each burn of CPU time is measured with the CPU-time clocks of the
 * burning process or thread, not with the wall clock: a loaded host makes
 * the test run longer, but does not change the result.  Without the
 * CPU-time clocks, or when they do not advance, the time cases are
 * skipped.  The children are this
 * program again, started with posix_spawn().
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME          "rusage"

/* The work of the child "burn": user work, then read() of /dev/zero (ms),
 * and the size of the memory that it writes
 */

#define BURN_USER     200
#define BURN_SYSTEM   100
#define BURN_SIZE     (512 * 1024)  /* w4maxrss wants 3/4 of it: 384 KiB */

/* The exit code of the child "burn" */

#define BURN_STATUS   7

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct rusage_s
{
  FAR char *self;    /* The path of this program */
  bool      cputime; /* The CPU-time clocks work */
  int       fails;   /* The number of failed checks */
  int       skips;   /* The number of skipped cases */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile unsigned long g_sink;
static clockid_t g_pclock = CLOCK_PROCESS_CPUTIME_ID;
static clockid_t g_tclock = CLOCK_THREAD_CPUTIME_ID;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void result(FAR struct rusage_s *t, FAR const char *name, bool ok,
                   FAR const char *fmt, long long a, long long b)
{
  printf(NAME ": %-10s ", name);
  printf(fmt, a, b);
  printf(" %s\n", ok ? "PASS" : "FAIL");
  t->fails += !ok;
}

static void skip(FAR struct rusage_s *t, FAR const char *name,
                 FAR const char *why)
{
  printf(NAME ": %-10s %s SKIP\n", name, why);
  t->skips++;
}

static long long ts_ms(FAR const struct timespec *ts)
{
  return ts->tv_sec * 1000LL + ts->tv_nsec / 1000000;
}

static long long tv_ms(FAR const struct timeval *tv)
{
  return tv->tv_sec * 1000LL + tv->tv_usec / 1000;
}

static long long clk_ms(clockid_t id)
{
  struct timespec ts;

  if (clock_gettime(id, &ts) != 0)
    {
      clock_gettime(CLOCK_MONOTONIC, &ts);
    }

  return ts_ms(&ts);
}

/* Use the CPU-time clocks if they work and advance (the CPU time needs
 * a running perf counter), else the wall clock
 */

static bool clocks_init(void)
{
  struct timespec ts;
  long long start;
  long long end;

  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0 &&
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
    {
      start = clk_ms(CLOCK_PROCESS_CPUTIME_ID);
      end   = clk_ms(CLOCK_MONOTONIC) + 20;
      while (clk_ms(CLOCK_MONOTONIC) < end)
        {
          g_sink++;
        }

      if (clk_ms(CLOCK_PROCESS_CPUTIME_ID) - start >= 10)
        {
          return true;
        }
    }

  g_pclock = CLOCK_MONOTONIC;
  g_tclock = CLOCK_MONOTONIC;
  return false;
}

/* User work until the clock id advanced by ms */

static void burn_user(clockid_t id, long long ms)
{
  long long end = clk_ms(id) + ms;
  unsigned long x = g_sink + 1;
  long i;

  while (clk_ms(id) < end)
    {
      for (i = 0; i < 100000; i++)
        {
          x = x * 1103515245ul + 12345ul;
        }

      g_sink = x;
    }
}

/* Work in the kernel until the process clock advanced by ms: read() of
 * /dev/zero clears the buffer in the kernel.  Without /dev/zero getppid().
 */

static void burn_system(long long ms)
{
  static char buf[16384];
  long long end = clk_ms(g_pclock) + ms;
  int fd = open("/dev/zero", O_RDONLY | O_CLOEXEC);
  int i;

  while (clk_ms(g_pclock) < end)
    {
      for (i = 0; i < 16; i++)
        {
          if (fd >= 0)
            {
              if (read(fd, buf, sizeof(buf)) < 0)
                {
                  close(fd);
                  fd = -1;
                }
            }
          else
            {
              g_sink += getppid();
            }
        }
    }

  if (fd >= 0)
    {
      close(fd);
    }
}

/* Start a child with posix_spawn().  Return its process ID, or 0. */

static pid_t child_start(FAR struct rusage_s *t, FAR char *cmd,
                         FAR char *arg)
{
  FAR char *argv[5];
  pid_t pid = 0;
  int ret;

  argv[0] = t->self;
  argv[1] = "child";
  argv[2] = cmd;
  argv[3] = arg;
  argv[4] = NULL;

  ret = posix_spawn(&pid, t->self, NULL, NULL, argv, NULL);
  if (ret != 0)
    {
      printf(NAME ": posix_spawn() of %s failed: %d\n", cmd, ret);
      return 0;
    }

  return pid;
}

/* The child "burn": it writes BURN_SIZE bytes (with address environments:
 * else they would stay allocated in the common heap), does BURN_USER ms of
 * user work and BURN_SYSTEM ms of read() by its CPU-time clock, and exits
 * with BURN_STATUS.  The memory is not freed: its pages count until the
 * exit.
 */

static int child_burn(void)
{
#ifdef CONFIG_ARCH_ADDRENV
  FAR unsigned char *p = malloc(BURN_SIZE);

  if (p == NULL)
    {
      return 96;
    }

  memset(p, 0x5a, BURN_SIZE);
  g_sink += p[BURN_SIZE / 2];
#endif

  burn_user(g_pclock, BURN_USER);
  burn_system(BURN_SYSTEM);
  return BURN_STATUS;
}

/* The child "grand": it waits for a child "spin" of 150 ms, then does
 * 30 ms of user work
 */

static int child_grand(FAR struct rusage_s *t)
{
  pid_t pid;

  pid = child_start(t, "spin", "150");
  if (pid <= 0 || waitpid(pid, NULL, 0) != pid)
    {
      return 98;
    }

  burn_user(g_pclock, 30);
  return 0;
}

static int child_main(FAR struct rusage_s *t, FAR const char *cmd,
                      FAR const char *arg)
{
  if (strcmp(cmd, "burn") == 0)
    {
      return child_burn();
    }
  else if (strcmp(cmd, "grand") == 0)
    {
      return child_grand(t);
    }
  else if (strcmp(cmd, "spin") == 0)
    {
      burn_user(g_pclock, atoi(arg));
      return 0;
    }

  return 97;
}

#ifndef CONFIG_DISABLE_PTHREAD
static FAR void *thread_main(FAR void *arg)
{
  burn_user(g_tclock, 150);
  return NULL;
}
#endif

/* getrusage() with a who that is not valid fails with EINVAL */

static void test_einval(FAR struct rusage_s *t)
{
  struct rusage ru;
  int ret;

  errno = 0;
  ret = getrusage(-12345, &ru);
  result(t, "einval", ret == -1 && errno == EINVAL,
         "getrusage(-12345) returned %lld errno %lld (want -1 EINVAL)",
         ret, errno);
}

/* wait4() of the child "burn", RUSAGE_CHILDREN before and after the reap,
 * and RUSAGE_SELF of the parent
 */

static void test_wait4(FAR struct rusage_s *t)
{
  struct rusage self0;
  struct rusage self_spawn;
  struct rusage self1;
  struct rusage ch0;
  struct rusage ch1;
  struct rusage ch2;
  struct rusage ru;
  siginfo_t si;
  long long start;
  long long wall;
  long long u;
  long long du;
  long long d;
  int status;
  pid_t pid;
  pid_t ret;

  memset(&ch0, 0, sizeof(ch0));
  memset(&self0, 0, sizeof(self0));
  getrusage(RUSAGE_CHILDREN, &ch0);
  getrusage(RUSAGE_SELF, &self0);

  start = clk_ms(CLOCK_MONOTONIC);
  pid = child_start(t, "burn", "");
  if (pid <= 0)
    {
      t->fails++;
      return;
    }

  /* The parent loads the child in posix_spawn(): count from here */

  memset(&self_spawn, 0, sizeof(self_spawn));
  getrusage(RUSAGE_SELF, &self_spawn);

  /* Wait until the child has ended, without the reap.  The CPU time of
   * the child is not more than the time from its start to its end.
   */

  memset(&si, 0, sizeof(si));
  ret = waitid(P_PID, pid, &si, WEXITED | WNOWAIT);
  wall = clk_ms(CLOCK_MONOTONIC) - start;
  memset(&ch1, 0, sizeof(ch1));
  getrusage(RUSAGE_CHILDREN, &ch1);
  d = tv_ms(&ch1.ru_utime) - tv_ms(&ch0.ru_utime);
  result(t, "chbefore", ret == 0 && si.si_pid == pid && d == 0,
         "children grew by %lld ms before the reap (want 0), si_pid %lld",
         d, si.si_pid);

  memset(&ru, 0, sizeof(ru));
  status = 0;
  ret = wait4(pid, &status, 0, &ru);
  memset(&self1, 0, sizeof(self1));
  memset(&ch2, 0, sizeof(ch2));
  getrusage(RUSAGE_SELF, &self1);
  getrusage(RUSAGE_CHILDREN, &ch2);

  result(t, "w4status", ret == pid && WIFEXITED(status) &&
         WEXITSTATUS(status) == BURN_STATUS,
         "returned %lld, status 0x%llx", ret, status);

  u = tv_ms(&ru.ru_utime);
  printf(NAME ": the child used %d ms of CPU time in %lld ms; wait4() "
         "gave utime %lld ms, maxrss %ld KiB\n", BURN_USER + BURN_SYSTEM,
         wall, u, ru.ru_maxrss);

  if (t->cputime)
    {
      result(t, "w4utime", u * 10 >= (BURN_USER + BURN_SYSTEM) * 9 &&
             u <= wall + 20,
             "utime %lld ms, the child ran %lld ms (want 90 %% of the CPU "
             "time .. the run time)", u, wall);
    }
  else
    {
      skip(t, "w4utime", "no CPU-time clocks");
    }

  result(t, "w4stime", ru.ru_stime.tv_sec == 0 && ru.ru_stime.tv_usec == 0,
         "stime %lld s %lld us (want 0: not counted apart)",
         ru.ru_stime.tv_sec, ru.ru_stime.tv_usec);

#ifdef CONFIG_ARCH_ADDRENV
  /* The child is this program, as the parent, and wrote BURN_SIZE more.
   * Its heap grows by BURN_SIZE, or (armv7-a) the whole heap region is in
   * memory from the start.
   */

  result(t, "w4maxrss", self0.ru_maxrss > 0 &&
         ru.ru_maxrss >= self0.ru_maxrss &&
         ru.ru_maxrss >= (BURN_SIZE / 1024) * 3 / 4 &&
         ru.ru_maxrss < 4L * 1024 * 1024,
         "maxrss %lld KiB, of the parent %lld KiB (want 384 KiB, and not "
         "less than the parent)", ru.ru_maxrss, self0.ru_maxrss);
#else
  skip(t, "w4maxrss", "no address environments");
#endif

  if (t->cputime)
    {
      du = tv_ms(&ch2.ru_utime) - tv_ms(&ch1.ru_utime);
      result(t, "chafter", u > 0 && llabs(du - u) <= 10 + u / 50 &&
             ch2.ru_maxrss >= ru.ru_maxrss,
             "children grew by %lld ms after the reap (wait4() %lld ms)",
             du, u);

      d = tv_ms(&self1.ru_utime) - tv_ms(&self_spawn.ru_utime);
      result(t, "selfnochld", d < 100,
             "self grew by %lld ms while the child used %lld ms", d,
             BURN_USER + BURN_SYSTEM);
    }
  else
    {
      skip(t, "chafter", "no CPU-time clocks");
      skip(t, "selfnochld", "no CPU-time clocks");
    }
}

/* wait3() of the child "grand": its waited-for child counts */

static void test_wait3(FAR struct rusage_s *t)
{
  struct rusage ru;
  long long u;
  int status;
  pid_t pid;
  pid_t ret;

  if (!t->cputime)
    {
      skip(t, "w3grand", "no CPU-time clocks");
      return;
    }

  pid = child_start(t, "grand", "");
  if (pid <= 0)
    {
      t->fails++;
      return;
    }

  memset(&ru, 0, sizeof(ru));
  status = 0;
  ret = wait3(&status, 0, &ru);
  u = tv_ms(&ru.ru_utime);
  result(t, "w3grand", ret == pid && WIFEXITED(status) &&
         WEXITSTATUS(status) == 0 && u >= 150,
         "status 0x%llx, utime %lld ms (want >= 150: the child 30 and its "
         "child 150)", status, u);
}

/* RUSAGE_SELF over a thread that ended and over work of the main thread */

static void test_self(FAR struct rusage_s *t)
{
  struct rusage self0;
  struct rusage self1;
#ifndef CONFIG_DISABLE_PTHREAD
  pthread_t th;
#endif
  long long d;

  if (!t->cputime)
    {
      skip(t, "selfthread", "no CPU-time clocks");
      skip(t, "selfgrow", "no CPU-time clocks");
      return;
    }

#ifndef CONFIG_DISABLE_PTHREAD
  getrusage(RUSAGE_SELF, &self0);
  if (pthread_create(&th, NULL, thread_main, NULL) != 0)
    {
      skip(t, "selfthread", "pthread_create() failed");
    }
  else
    {
      pthread_join(th, NULL);
      getrusage(RUSAGE_SELF, &self1);
      d = tv_ms(&self1.ru_utime) - tv_ms(&self0.ru_utime);
      result(t, "selfthread", d >= 120,
             "self grew by %lld ms over the %lld ms of a thread that ended",
             d, 150);
    }
#else
  skip(t, "selfthread", "no pthreads");
#endif

  getrusage(RUSAGE_SELF, &self0);
  burn_user(g_tclock, 100);
  getrusage(RUSAGE_SELF, &self1);
  d = tv_ms(&self1.ru_utime) - tv_ms(&self0.ru_utime);
  result(t, "selfgrow", d >= 80,
         "self grew by %lld ms over %lld ms of work of the main thread",
         d, 100);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct rusage_s t;

  t.self    = argv[0];
  t.cputime = clocks_init();
  t.fails   = 0;
  t.skips   = 0;

  if (argc >= 3 && strcmp(argv[1], "child") == 0)
    {
      return child_main(&t, argv[2], argc > 3 ? argv[3] : "");
    }

  if (!t.cputime)
    {
      printf(NAME ": no CPU-time clocks: the time cases are skipped\n");
    }

  test_einval(&t);
  test_wait4(&t);
  test_wait3(&t);
  test_self(&t);

  printf(NAME ": done, %d failed, %d skipped\n", t.fails, t.skips);
  return t.fails != 0;
}
