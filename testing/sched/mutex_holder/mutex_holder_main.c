/****************************************************************************
 * apps/testing/sched/mutex_holder/mutex_holder_main.c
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

/* The holder of a mutex in user memory.  A pthread mutex keeps the thread
 * ID of its holder in the memory of the process.  A thread that blocks on
 * a PTHREAD_PRIO_INHERIT mutex gives its priority to the holder.  The
 * process can write any thread ID there, so the kernel must check the
 * holder before it changes that thread.  The test writes the holder word
 * and reads the priority of the named thread (the "target") during the
 * wait.  Cases (each one in its own child process, but not "exit"):
 *
 *   kthread         a PI mutex names a kernel thread; timed lock: EPERM,
 *                   the target keeps its priority
 *   kthread-lock    the same with pthread_mutex_lock(): EPERM
 *   otherproc       a private PI mutex names a thread of a child process:
 *                   EPERM, the target keeps its priority
 *   samegroup       a PI mutex names another thread of this process: the
 *                   target gets the priority during the wait, ETIMEDOUT
 *   shared          a process-shared PI mutex in MAP_SHARED memory that a
 *                   child really holds: the child gets the priority, and
 *                   the waiter gets the mutex after the unlock
 *   shared-forge    a mutex in MAP_SHARED memory names a child that maps
 *                   it: the target gets the priority, ETIMEDOUT
 *   vfork           a thread of this process holds a private mutex; a
 *                   vfork() child waits for it: ETIMEDOUT, not EPERM
 *   otherproc-nopi  as otherproc, but the mutex has no priority protocol:
 *                   the lock waits (ETIMEDOUT), the target keeps its
 *                   priority
 *   exit            always the last one, after the other cases (all of them
 *                   or the ones that the arguments name): their threads are
 *                   gone, so the page pool has no more used pages than
 *                   before.  A thread that cannot end in the kernel, for
 *                   example because a lock that failed keeps a reference
 *                   to it, keeps the pages of its process
 *
 * Linux gives the same results for the locks (FUTEX_LOCK_PI gives EPERM for
 * a kernel thread and for a thread of another process with
 * FUTEX_PRIVATE_FLAG).  Run it as a user that can use SCHED_FIFO, and start
 * no other program during the test: "exit" sees the pages of all processes.
 * A case whose target already runs at the priority of the waiter is
 * INVALID.  A case that needs priority inheritance, memory shared between
 * processes or the page pool in /proc/meminfo is skipped without it.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifdef CONFIG_PTHREAD_MUTEX_TYPES
#  define MUTEX_SEM(m) (&(m)->mutex.mutex.sem)
#else
#  define MUTEX_SEM(m) (&(m)->mutex.sem)
#endif

#define WAIT_MS   1000  /* Time limit of a timed lock */
#define LOOK_MS   300   /* When the main thread reads the priority */
#define EXIT_MS   5000  /* Time limit for the end of the threads */

#define PASS      0
#define FAIL      1
#define INVALID   2
#define SKIP      3

/* The priority of the waiters (SCHED_FIFO) */

#define WPRIO     (sched_get_priority_max(SCHED_FIFO) - 1)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct waiter_s
{
  FAR pthread_mutex_t *m;
  bool forged;           /* The holder word is written by the test */
  bool timed;
  volatile bool done;
  int ret;
};

struct shm_s
{
  pthread_mutex_t m;
  volatile int word;     /* For the check of the sharing */
};

struct vfork_s
{
  FAR pthread_mutex_t *m;
  int fds[2];
  volatile int locked;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* The priority that the thread runs at now, with a boost (procfs).
 * sched_getparam() gives the base priority.
 */

static int curprio(pid_t tid)
{
  char path[64];
  char line[128];
  FAR FILE *f;
  int prio = -1;

  snprintf(path, sizeof(path), "/proc/%d/status", tid);
  f = fopen(path, "re");
  if (f == NULL)
    {
      return -1;
    }

  while (fgets(line, sizeof(line), f) != NULL)
    {
      if (strncmp(line, "Priority:", 9) == 0)
        {
          prio = atoi(line + 9);
          break;
        }
    }

  fclose(f);
  return prio;
}

/* The used bytes of the page pool of a kernel build, from the line
 * "<total> <used> <free> <maxfree> Page".  False if there is no such line.
 */

static bool pages_used(FAR unsigned long *used)
{
  char line[128];
  bool found = false;
  FAR FILE *f;

  f = fopen("/proc/meminfo", "re");
  if (f == NULL)
    {
      return false;
    }

  while (!found && fgets(line, sizeof(line), f) != NULL)
    {
      found = strstr(line, " Page\n") != NULL &&
              sscanf(line, "%*u %lu", used) == 1;
    }

  fclose(f);
  return found;
}

static void deadline(FAR struct timespec *ts, int ms)
{
  clock_gettime(CLOCK_REALTIME, ts);
  ts->tv_sec += ms / 1000;
  ts->tv_nsec += (ms % 1000) * 1000000;
  if (ts->tv_nsec >= 1000000000)
    {
      ts->tv_sec++;
      ts->tv_nsec -= 1000000000;
    }
}

static void msleep(int ms)
{
  struct timespec ts;

  ts.tv_sec = ms / 1000;
  ts.tv_nsec = (ms % 1000) * 1000000;
  while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
    {
    }
}

static int mkmutex(FAR pthread_mutex_t *m, bool shared, int proto)
{
  pthread_mutexattr_t ma;
  int ret;

  pthread_mutexattr_init(&ma);
  ret = pthread_mutexattr_setprotocol(&ma, proto);
  if (ret == 0 && shared)
    {
      ret = pthread_mutexattr_setpshared(&ma, PTHREAD_PROCESS_SHARED);
    }

  if (ret == 0)
    {
      ret = pthread_mutex_init(m, &ma);
    }

  pthread_mutexattr_destroy(&ma);
  return ret;
}

/* Write the holder word: the mutex looks held by tid */

static void forge(FAR pthread_mutex_t *m, pid_t tid)
{
  MUTEX_SEM(m)->val.mholder = tid;
}

static int report(FAR const char *name, int verdict, FAR const char *detail)
{
  static FAR const char * const names[] =
  {
    "PASS", "FAIL", "INVALID", "SKIP"
  };

  printf("mutex_holder: CASE %s %s %s\n", name, names[verdict], detail);
  fflush(stdout);
  return verdict;
}

static FAR void *waiter(FAR void *arg)
{
  FAR struct waiter_s *w = arg;
  struct timespec ts;

  if (!w->timed)
    {
      w->ret = pthread_mutex_lock(w->m);
    }
  else
    {
      deadline(&ts, w->forged ? WAIT_MS : 5000);
      w->ret = pthread_mutex_timedlock(w->m, &ts);
    }

  if (w->ret == 0 && !w->forged)
    {
      pthread_mutex_unlock(w->m);
    }

  w->done = true;
  return NULL;
}

/* A thread at the priority of the waiter (SCHED_FIFO) */

static int start_waiter(FAR pthread_t *th, FAR struct waiter_s *w)
{
  pthread_attr_t attr;
  struct sched_param sp;
  int ret;

  pthread_attr_init(&attr);
  pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
  pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
  memset(&sp, 0, sizeof(sp));
  sp.sched_priority = WPRIO;
  pthread_attr_setschedparam(&attr, &sp);
  ret = pthread_create(th, &attr, waiter, w);
  pthread_attr_destroy(&attr);
  return ret;
}

/* The kernel thread of lowest priority that is not an idle thread */

static pid_t find_kthread(void)
{
  FAR struct dirent *de;
  FAR DIR *d = opendir("/proc");
  pid_t best = -1;
  int bestprio = 1 << 30;

  if (d == NULL)
    {
      return -1;
    }

  while ((de = readdir(d)) != NULL)
    {
      char path[64];
      char line[128];
      bool kthread = false;
      bool idle = false;
      FAR FILE *f;
      pid_t pid;
      int prio;

      if (de->d_name[0] < '1' || de->d_name[0] > '9')
        {
          continue;
        }

      pid = atoi(de->d_name);
      snprintf(path, sizeof(path), "/proc/%d/status", pid);
      f = fopen(path, "re");
      if (f == NULL)
        {
          continue;
        }

      while (fgets(line, sizeof(line), f) != NULL)
        {
          if (strncmp(line, "Type:", 5) == 0 &&
              strstr(line, "Kthread") != NULL)
            {
              kthread = true;
            }

          if (strncmp(line, "Name:", 5) == 0 &&
              (strstr(line, "Idle") != NULL || strstr(line, "IDLE") != NULL))
            {
              idle = true;
            }
        }

      fclose(f);
      if (!kthread || idle)
        {
          continue;
        }

      prio = curprio(pid);
      if (prio >= 0 && prio < bestprio)
        {
          best = pid;
          bestprio = prio;
        }
    }

  closedir(d);
  return best;
}

/* A child process that waits on a pipe until the parent closes it */

static pid_t sleeper(FAR int *wfd)
{
  int fds[2];
  pid_t pid;
  char c;

  if (pipe(fds) < 0)
    {
      return -1;
    }

  pid = fork();
  if (pid == 0)
    {
      close(fds[1]);
      while (read(fds[0], &c, 1) < 0 && errno == EINTR)
        {
        }

      _exit(0);
    }

  close(fds[0]);
  *wfd = fds[1];
  return pid;
}

static void reap(pid_t pid, int wfd)
{
  int status;

  close(wfd);
  if (pid > 0)
    {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
    }
}

/* The holder word of m names target.  A waiter locks m (timed or not) and
 * the main thread reads the priority of the target before, during and
 * after the wait.  want_boost: the target must get the priority during the
 * wait and lose it after a timed wait.  want_ret: the result of the lock.
 */

static int forged_case(FAR const char *name, FAR pthread_mutex_t *m,
                       pid_t target, bool timed, bool want_boost,
                       int want_ret)
{
  struct waiter_s w;
  pthread_t th;
  char d[200];
  int before;
  int during;
  int after = -1;
  bool ok;
  int i;

  if (target <= 0)
    {
      return report(name, INVALID, "no target thread");
    }

  before = curprio(target);
  if (before < 0 || before >= WPRIO)
    {
      snprintf(d, sizeof(d), "target %d priority %d, waiter %d",
               target, before, WPRIO);
      return report(name, INVALID, d);
    }

  memset(&w, 0, sizeof(w));
  w.m = m;
  w.forged = true;
  w.timed = timed;
  forge(m, target);
  if (start_waiter(&th, &w) != 0)
    {
      return report(name, INVALID, "no SCHED_FIFO waiter");
    }

  msleep(LOOK_MS);
  during = curprio(target);

  /* A timed wait ends by itself.  An untimed one that still waits ends
   * with this process.
   */

  for (i = 0; i < (WAIT_MS + 1000) / 10 && !w.done; i++)
    {
      msleep(10);
    }

  if (w.done)
    {
      pthread_join(th, NULL);
      after = curprio(target);
    }

  ok = (want_boost ? during != before : during == before) &&
       w.done && w.ret == want_ret && (!want_boost || after == before);
  snprintf(d, sizeof(d), "target %d priority %d/%d/%d, lock %s %d (want "
           "%d, %s)", target, before, during, after,
           w.done ? "returned" : "still waits", w.done ? w.ret : 0,
           want_ret, want_boost ? "a boost" : "no change");
  return report(name, ok ? PASS : FAIL, d);
}

static FAR void *helper(FAR void *arg)
{
  FAR int *fds = arg;
  char c;

  fds[2] = gettid();
  while (read(fds[0], &c, 1) < 0 && errno == EINTR)
    {
    }

  return NULL;
}

static int samegroup_case(FAR const char *name, FAR pthread_mutex_t *m)
{
  int fds[3] =
  {
    -1, -1, 0
  };

  pthread_t th;
  int ret;
  int i;

  if (pipe(fds) < 0 || pthread_create(&th, NULL, helper, fds) != 0)
    {
      return report(name, INVALID, "no helper thread");
    }

  for (i = 0; i < 500 && fds[2] == 0; i++)
    {
      msleep(10);
    }

  msleep(50);
  ret = forged_case(name, m, fds[2], true, true, ETIMEDOUT);
  close(fds[1]);
  pthread_join(th, NULL);
  close(fds[0]);
  return ret;
}

static FAR void *vholder(FAR void *arg)
{
  FAR struct vfork_s *v = arg;
  char c;

  if (pthread_mutex_lock(v->m) != 0)
    {
      v->locked = -1;
      return NULL;
    }

  v->locked = 1;
  while (read(v->fds[0], &c, 1) < 0 && errno == EINTR)
    {
    }

  pthread_mutex_unlock(v->m);
  return NULL;
}

/* A thread of this process holds m; a vfork() child waits for it */

static int vfork_case(FAR const char *name, FAR pthread_mutex_t *m)
{
  struct vfork_s v;
  pthread_t th;
  char d[100];
  int status = 0;
  pid_t pid;
  int ret;
  int i;

  memset(&v, 0, sizeof(v));
  v.m = m;
  if (pipe(v.fds) < 0 || pthread_create(&th, NULL, vholder, &v) != 0)
    {
      return report(name, INVALID, "no holder thread");
    }

  for (i = 0; i < 500 && v.locked == 0; i++)
    {
      msleep(10);
    }

  if (v.locked != 1)
    {
      return report(name, INVALID, "the holder did not lock the mutex");
    }

  pid = vfork();
  if (pid == 0)
    {
      struct timespec ts;

      deadline(&ts, 500);
      _exit(pthread_mutex_timedlock(m, &ts) & 0xff);
    }

  if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status))
    {
      ret = -1;
    }
  else
    {
      ret = WEXITSTATUS(status);
    }

  close(v.fds[1]);
  pthread_join(th, NULL);
  close(v.fds[0]);
  snprintf(d, sizeof(d), "lock in the vfork() child %d (want %d)",
           ret, ETIMEDOUT);
  return report(name, ret == ETIMEDOUT ? PASS : FAIL, d);
}

/* A child writes the page: does the parent see it? */

static bool shm_works(FAR volatile int *word)
{
  int status;
  pid_t pid;

  *word = 0;
  pid = fork();
  if (pid == 0)
    {
      *word = 1;
      _exit(0);
    }

  return pid > 0 && waitpid(pid, &status, 0) == pid && *word == 1;
}

static int shared_case(FAR const char *name, FAR pthread_mutex_t *m)
{
  struct waiter_s w;
  pthread_t th;
  int ready[2];
  int go[2];
  int before;
  int during;
  char c = 0;
  char d[160];
  pid_t pid;

  if (pipe(ready) < 0 || pipe(go) < 0)
    {
      return report(name, INVALID, "no pipe");
    }

  pid = fork();
  if (pid == 0)
    {
      close(ready[0]);
      close(go[1]);
      c = pthread_mutex_lock(m) == 0 ? 'L' : 'E';
      write(ready[1], &c, 1);
      while (read(go[0], &c, 1) < 0 && errno == EINTR)
        {
        }

      pthread_mutex_unlock(m);
      _exit(0);
    }

  close(ready[1]);
  close(go[0]);
  if (read(ready[0], &c, 1) != 1 || c != 'L')
    {
      reap(pid, go[1]);
      return report(name, INVALID, "the child did not lock the mutex");
    }

  before = curprio(pid);
  if (before < 0 || before >= WPRIO)
    {
      reap(pid, go[1]);
      snprintf(d, sizeof(d), "holder priority %d, waiter %d", before,
               WPRIO);
      return report(name, INVALID, d);
    }

  memset(&w, 0, sizeof(w));
  w.m = m;
  w.timed = true;
  if (start_waiter(&th, &w) != 0)
    {
      reap(pid, go[1]);
      return report(name, INVALID, "no SCHED_FIFO waiter");
    }

  msleep(LOOK_MS);
  during = curprio(pid);
  write(go[1], &c, 1);
  pthread_join(th, NULL);
  reap(pid, go[1]);
  close(ready[0]);
  snprintf(d, sizeof(d), "holder %d priority %d/%d, lock after the "
           "unlock %d (want 0)", pid, before, during, w.ret);
  return report(name, during != before && w.ret == 0 ? PASS : FAIL, d);
}

static int run_case(FAR const char *name)
{
  static pthread_mutex_t pim;
  static pthread_mutex_t npm;
  FAR struct shm_s *shm;
  bool havepi;
  int wfd = -1;
  pid_t pid;
  int ret;

  havepi = mkmutex(&pim, false, PTHREAD_PRIO_INHERIT) == 0;
  if (mkmutex(&npm, false, PTHREAD_PRIO_NONE) != 0)
    {
      return report(name, INVALID, "no PTHREAD_PRIO_NONE mutex");
    }

  if (strcmp(name, "vfork") == 0)
    {
      return vfork_case(name, havepi ? &pim : &npm);
    }
  else if (strcmp(name, "otherproc-nopi") == 0)
    {
      pid = sleeper(&wfd);
      ret = forged_case(name, &npm, pid, true, false, ETIMEDOUT);

      reap(pid, wfd);
      return ret;
    }

  if (!havepi)
    {
      return report(name, SKIP, "no priority inheritance");
    }

  if (strcmp(name, "kthread") == 0 || strcmp(name, "kthread-lock") == 0)
    {
      return forged_case(name, &pim, find_kthread(),
                         strcmp(name, "kthread") == 0, false, EPERM);
    }
  else if (strcmp(name, "otherproc") == 0)
    {
      pid = sleeper(&wfd);
      ret = forged_case(name, &pim, pid, true, false, EPERM);
      reap(pid, wfd);
      return ret;
    }
  else if (strcmp(name, "samegroup") == 0)
    {
      return samegroup_case(name, &pim);
    }
  else if (strcmp(name, "shared") != 0 && strcmp(name, "shared-forge") != 0)
    {
      return report(name, INVALID, "unknown case");
    }

  shm = mmap(NULL, sizeof(*shm), PROT_READ | PROT_WRITE,
             MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (shm == MAP_FAILED || !shm_works(&shm->word))
    {
      return report(name, SKIP, "no memory shared between processes");
    }

  memset(shm, 0, sizeof(*shm));
  if (mkmutex(&shm->m, true, PTHREAD_PRIO_INHERIT) != 0)
    {
      return report(name, INVALID, "no process-shared PI mutex");
    }

  if (strcmp(name, "shared") == 0)
    {
      return shared_case(name, &shm->m);
    }

  pid = sleeper(&wfd);
  ret = forged_case(name, &shm->m, pid, true, true, ETIMEDOUT);
  reap(pid, wfd);
  return ret;
}

/* The threads of the cases must be gone, with the pages of their processes.
 * The system can free the pages some time after waitpid() returns, so look
 * again until the time limit.
 */

static int exit_case(FAR const char *name, bool havepool,
                     unsigned long before)
{
  unsigned long after = 0;
  char d[80];
  int i;

  if (!havepool)
    {
      return report(name, SKIP, "no page pool in /proc/meminfo");
    }

  for (i = 0; i < EXIT_MS / 100; i++)
    {
      if (!pages_used(&after))
        {
          return report(name, INVALID, "cannot read /proc/meminfo");
        }

      if (after <= before)
        {
          break;
        }

      msleep(100);
    }

  snprintf(d, sizeof(d), "page pool used %lu -> %lu", before, after);
  return report(name, after <= before ? PASS : FAIL, d);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static FAR const char * const all[] =
  {
    "kthread", "kthread-lock", "otherproc", "samegroup", "shared",
    "shared-forge", "vfork", "otherproc-nopi"
  };

  struct sched_param sp;
  int count[4] =
  {
    0
  };

  int n = argc > 1 ? argc - 1 : nitems(all);
  unsigned long before = 0;
  bool havepool;
  int i;

  /* The main thread and the targets run at the lowest priority, the
   * waiters at WPRIO.
   */

  memset(&sp, 0, sizeof(sp));
  sp.sched_priority = sched_get_priority_min(SCHED_FIFO);
  if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
    {
      printf("mutex_holder: no SCHED_FIFO\n");
      return EXIT_FAILURE;
    }

  /* The pages of a program that ended just before must not count */

  msleep(LOOK_MS);
  havepool = pages_used(&before);

  for (i = 0; i < n; i++)
    {
      FAR const char *name = argc > 1 ? argv[i + 1] : all[i];
      int status = 0;
      pid_t pid;

      /* Each case in its own process: a lock that still waits ends with
       * it.
       */

      fflush(stdout);
      pid = fork();
      if (pid == 0)
        {
          _exit(run_case(name));
        }

      if (pid < 0 || waitpid(pid, &status, 0) != pid ||
          !WIFEXITED(status) || WEXITSTATUS(status) > SKIP)
        {
          printf("mutex_holder: CASE %s FAIL the case process ended with "
                 "status 0x%x\n", name, status);
          count[FAIL]++;
        }
      else
        {
          count[WEXITSTATUS(status)]++;
        }
    }

  count[exit_case("exit", havepool, before)]++;

  printf("mutex_holder: pass=%d fail=%d invalid=%d skip=%d\n",
         count[PASS], count[FAIL], count[INVALID], count[SKIP]);
  return count[FAIL] != 0 || count[INVALID] != 0 ?
         EXIT_FAILURE : EXIT_SUCCESS;
}
