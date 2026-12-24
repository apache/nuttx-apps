/****************************************************************************
 * apps/testing/ostest/fork.c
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
#include <malloc.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FORK_HEAPSIZE   256
#define FORK_PARENTMARK 0x5a
#define FORK_CHILDMARK  0xa5

/* Distinct values written through a pointer to a stack local, to check that
 * the child's stack is at the same virtual address as the parent's.
 */

#define FORK_STACKPARENT 0x1234
#define FORK_STACKCHILD  0x5678

/* fork_signal_test() sends signals to a child that runs user code.  It
 * needs the exit status of the child.
 */

#if defined(CONFIG_ENABLE_ALL_SIGNALS) && defined(CONFIG_SCHED_WAITPID) && \
    defined(CONFIG_SCHED_CHILD_STATUS)
#  define FORK_SIGNAL_TEST
#endif

#define FORK_NSIGNALS    3
#define FORK_SIGEXIT     42

/* fork_early_test(): the environment variable that the handler reads, the
 * exit status of a child that ran before the signal, and the time that the
 * parent waits for the child, in units of 100 ms.
 */

#define FORK_EARLYVAR    "OSTEST_FORK_EARLY"
#define FORK_EARLYLATE   43
#define FORK_EARLYWAIT   50

/* errno of the thread that calls fork(), to check the TLS of the child */

#define FORK_THREADERRNO 4321

/* fork() while other threads of the parent use the heap */

#define FORK_HEAPTHREADS 2
#define FORK_HEAPROUNDS  20

/* sbrk() has its own lock in the heap.  See its declaration in unistd.h. */

#if defined(CONFIG_MM_PGALLOC) && defined(CONFIG_ARCH_USE_MMU)
#  define FORK_HAVE_SBRK
#endif

/* fork() with a full heap: the largest free block, and the maximum number
 * of blocks that the test allocates to get there
 */

#define FORK_MAXFREE     128
#define FORK_MAXBLOCKS   1000

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* .data and .bss, which a fork() child must get its own copy of */

static volatile int  g_forkdata = 1;
static volatile int  g_forkbss;
static FAR unsigned char *g_forkheap;

/* Pointer to a local in fork_test()'s frame, taken before fork().  In .data
 * rather than on the stack:  the compiler could rematerialise a local
 * pointer from the current stack pointer, which would test nothing.
 */

static FAR volatile int *g_forkstackptr;

#ifdef FORK_SIGNAL_TEST
/* The handler calls that the child of fork_signal_test() counts */

static volatile sig_atomic_t g_forksignals;

/* What the handler of fork_early_test() does, and whether the code of the
 * child ran before the handler.
 */

static volatile sig_atomic_t g_forkearlymode;
static volatile sig_atomic_t g_forkearlyran;
#endif

#if !defined(CONFIG_DISABLE_PTHREAD) && defined(CONFIG_SCHED_WAITPID)
/* A semaphore that a thread of the parent waits on during fork() */

static sem_t g_forksem;
static volatile int g_forkwoken;

/* Set to stop the threads that use the heap */

static volatile bool g_forkheapstop;
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#if !defined(CONFIG_DISABLE_PTHREAD) && defined(CONFIG_SCHED_WAITPID)
/****************************************************************************
 * Name: fork_heapuser
 *
 * Description:
 *   A thread of the parent that uses the heap until g_forkheapstop.
 *
 ****************************************************************************/

static FAR void *fork_heapuser(FAR void *arg)
{
  FAR void *mem;
  size_t size = 16;

#ifdef FORK_HAVE_SBRK
  /* The second user takes the lock of sbrk() all the time */

  while (arg != NULL && !g_forkheapstop)
    {
      sbrk(0);
    }
#endif

  while (!g_forkheapstop)
    {
      mem = malloc(size);
      free(mem);
      size = size < 4096 ? size * 2 : 16;
    }

  return NULL;
}

/****************************************************************************
 * Name: fork_heap_test
 *
 * Description:
 *   fork() while other threads of the parent use the heap.  The heap of
 *   each child must be whole, with free locks: the child uses the heap
 *   and ends at once.  Returns 0 on success.
 *
 ****************************************************************************/

static int fork_heap_test(void)
{
  pthread_t users[FORK_HEAPTHREADS];
  struct sched_param param;
  pthread_attr_t attr;
  FAR void *mem;
  pid_t pid;
  int status;
  int ret = 0;
  int n;
  int i;
  int j;

  /* The heap users run at a lower priority: they run while the main
   * thread waits, and the main thread can stop one of them in malloc() or
   * sbrk().
   */

  sched_getparam(0, &param);
  param.sched_priority--;
  pthread_attr_init(&attr);
  pthread_attr_setschedparam(&attr, &param);

  g_forkheapstop = false;
  for (n = 0; n < FORK_HEAPTHREADS; n++)
    {
      if (pthread_create(&users[n], &attr, fork_heapuser,
                         (FAR void *)(uintptr_t)(n & 1)) != 0)
        {
          printf("fork_test: ERROR Failed to create a heap user\n");
          ret = -1;
          break;
        }
    }

  pthread_attr_destroy(&attr);
  usleep(10 * 1000);

  for (i = 0; ret == 0 && i < FORK_HEAPROUNDS; i++)
    {
      pid = fork();
      if (pid == 0)
        {
          for (j = 0; j < 8; j++)
            {
              mem = malloc(64 << j);
              if (mem == NULL)
                {
                  printf("fork_test: ERROR Child could not malloc()\n");
                  _exit(1);
                }

              free(mem);
            }

#ifdef FORK_HAVE_SBRK
          sbrk(0);
#endif
          _exit(0);
        }
      else if (pid < 0)
        {
          printf("fork_test: ERROR fork() failed: %d\n", errno);
          ret = -1;
          break;
        }

      /* The child ends at once.  It waits for ever if a lock of its heap
       * has the holder that it had in the parent.
       */

      for (j = 0; j < 30 && waitpid(pid, &status, WNOHANG) == 0; j++)
        {
          usleep(100 * 1000);
        }

      if (j >= 30)
        {
          printf("fork_test: ERROR Child %d waits for its heap (round %d)\n",
                 pid, i);
          kill(pid, SIGKILL);
          ret = -1;
        }
    }

  g_forkheapstop = true;
  while (n-- > 0)
    {
      pthread_join(users[n], NULL);
    }

  return ret;
}
#endif

/****************************************************************************
 * Name: fork_child
 *
 * Description:
 *   Everything here is forbidden to a vfork() child and permitted to a
 *   fork() child.  Returns the child's exit status.
 *
 ****************************************************************************/

static int fork_child(void)
{
  FAR char *scratch;

  /* The parent must see none of this. */

  g_forkdata = 2;
  g_forkbss  = 2;
  memset(g_forkheap, FORK_CHILDMARK, FORK_HEAPSIZE);

  /* A vfork() child may not call these; a fork() child may. */

  scratch = malloc(64);
  if (scratch == NULL)
    {
      printf("fork_test: ERROR Child could not malloc()\n");
      return 1;
    }

  strlcpy(scratch, "child", 64);
  printf("fork_test: Child running independently (%s)\n", scratch);
  free(scratch);

  /* Give the parent time to make its own writes, so that if the two shared
   * memory we would see the parent's values below rather than our own.
   */

  usleep(200 * 1000);

  if (g_forkdata != 2 || g_forkbss != 2)
    {
      printf("fork_test: ERROR Child saw the parent's writes: "
             "data=%d bss=%d\n", g_forkdata, g_forkbss);
      return 1;
    }

  if (g_forkheap[0] != FORK_CHILDMARK ||
      g_forkheap[FORK_HEAPSIZE - 1] != FORK_CHILDMARK)
    {
      printf("fork_test: ERROR Child saw the parent's heap writes\n");
      return 1;
    }

  return 0;
}

/****************************************************************************
 * Name: fork_fullheap_test
 *
 * Description:
 *   fork() when the heap of the parent has no large free block.  fork()
 *   must not allocate from this heap: the heap must not grow.  Returns 0 on
 *   success.
 *
 ****************************************************************************/

static int fork_fullheap_test(void)
{
  FAR void **list = NULL;
  FAR void **mem;
  struct mallinfo before;
  struct mallinfo after;
  pid_t pid;
  int ret = 0;
  int n;

  /* Half of the largest free block always fits, so the heap does not grow */

  before = mallinfo();
  for (n = 0; n < FORK_MAXBLOCKS && before.mxordblk > FORK_MAXFREE; n++)
    {
      mem = malloc(before.mxordblk / 2);
      if (mem == NULL)
        {
          break;
        }

      *mem = list;
      list = mem;
      before = mallinfo();
    }

  pid = fork();
  if (pid == 0)
    {
      _exit(0);
    }

  after = mallinfo();
  if (pid < 0)
    {
      printf("fork_test: ERROR fork() failed: %d\n", errno);
      ret = -1;
    }
  else
    {
#ifdef CONFIG_SCHED_WAITPID
      waitpid(pid, NULL, 0);
#endif
      if (after.arena != before.arena)
        {
          printf("fork_test: ERROR fork() changed the heap size of the "
                 "parent: %u -> %u\n", before.arena, after.arena);
          ret = -1;
        }
    }

  while (list != NULL)
    {
      mem = list;
      list = *mem;
      free(mem);
    }

  return ret;
}

#ifdef FORK_SIGNAL_TEST
/****************************************************************************
 * Name: fork_sighandler
 ****************************************************************************/

static void fork_sighandler(int signo)
{
  g_forksignals++;
}

/****************************************************************************
 * Name: fork_signal_test
 *
 * Description:
 *   Send signals with a handler to a fork() child that runs user code, not
 *   a system call.  The handler must run each time and the child must go
 *   on to its exit.  SIGCHLD gets its default action for the time of the
 *   test, so that the parent gets the exit status (see fork_test()).
 *
 ****************************************************************************/

static int fork_signal_test(void)
{
  struct sched_param param;
  struct sigaction act;
  struct sigaction oldusr1;
  struct sigaction oldchld;
  pid_t pid;
  int status = 0;
  int ret = 0;
  int i;

  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_DFL;
  sigaction(SIGCHLD, &act, &oldchld);

  act.sa_handler = fork_sighandler;
  sigaction(SIGUSR1, &act, &oldusr1);

  g_forksignals = 0;
  pid = fork();
  if (pid == 0)
    {
      /* Run below the parent, so that it runs while this loop runs, also
       * with one CPU and no round robin.
       */

      sched_getparam(0, &param);
      param.sched_priority--;
      sched_setparam(0, &param);

      while (g_forksignals < FORK_NSIGNALS)
        {
        }

      _exit(FORK_SIGEXIT);
    }
  else if (pid < 0)
    {
      printf("fork_test: ERROR fork() failed: %d\n", errno);
      ret = -1;
    }
  else
    {
      for (i = 0; i < FORK_NSIGNALS; i++)
        {
          usleep(100 * 1000);
          kill(pid, SIGUSR1);
        }

      if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
          WEXITSTATUS(status) != FORK_SIGEXIT)
        {
          printf("fork_test: ERROR The child did not run its signal "
                 "handler %d times: status 0x%04x\n", FORK_NSIGNALS,
                 status);
          ret = -1;
        }
    }

  sigaction(SIGUSR1, &oldusr1, NULL);
  sigaction(SIGCHLD, &oldchld, NULL);
  return ret;
}

/****************************************************************************
 * Name: fork_earlyhandler
 *
 * Description:
 *   The handler of fork_early_test().  It calls a function that takes a
 *   lock of the C library.  In the child it interrupts fork(), so it may
 *   call any function.
 *
 ****************************************************************************/

static void fork_earlyhandler(int signo)
{
  FAR const char *value;

  if (g_forkearlyran)
    {
      _exit(FORK_EARLYLATE);
    }

  if (g_forkearlymode == 0)
    {
      exit(FORK_SIGEXIT);
    }

  value = getenv(FORK_EARLYVAR);
  _exit(value != NULL && strcmp(value, "1") == 0 ? FORK_SIGEXIT : 1);
}

/****************************************************************************
 * Name: fork_early_case
 *
 * Description:
 *   Send SIGUSR2 to a fork() child before it runs.  The parent runs with
 *   SCHED_FIFO (on CPU 0 with SMP) and the child inherits that, so the
 *   child runs only when the parent waits.  The handler runs on the first
 *   return of the child to user mode, so in fork() of the child.  The
 *   handler must not wait for a lock that fork() holds.  Returns 0 on
 *   success, 1 if the child ran before the signal, -1 on a failure.
 *
 ****************************************************************************/

static int fork_early_case(FAR const char *name, int mode)
{
  struct sched_param oldparam;
  struct sigaction act;
  struct sigaction oldusr2;
  int oldpolicy;
#ifdef CONFIG_SMP
  cpu_set_t cpuset;
  cpu_set_t oldcpuset;
#endif
  pid_t pid;
  int status = 0;
  int ret = 0;
  int i = 0;

#ifdef CONFIG_SMP
  sched_getaffinity(0, sizeof(oldcpuset), &oldcpuset);
  CPU_ZERO(&cpuset);
  CPU_SET(0, &cpuset);
  sched_setaffinity(0, sizeof(cpuset), &cpuset);
#endif

  oldpolicy = sched_getscheduler(0);
  sched_getparam(0, &oldparam);
  sched_setscheduler(0, SCHED_FIFO, &oldparam);

  memset(&act, 0, sizeof(act));
  act.sa_handler = fork_earlyhandler;
  sigaction(SIGUSR2, &act, &oldusr2);
  g_forkearlymode = mode;
  g_forkearlyran = 0;

  fflush(stdout);
  pid = fork();
  if (pid == 0)
    {
      /* Only if the child runs before the signal */

      g_forkearlyran = 1;
      for (; ; )
        {
          pause();
        }
    }
  else if (pid < 0)
    {
      printf("fork_test: ERROR fork() failed: %d\n", errno);
      ret = -1;
    }
  else
    {
      kill(pid, SIGUSR2);

      for (i = 0; i < FORK_EARLYWAIT; i++)
        {
          if (waitpid(pid, &status, WNOHANG) == pid)
            {
              break;
            }

          usleep(100 * 1000);
        }

      if (i >= FORK_EARLYWAIT)
        {
          /* Do not wait for the child: SIGKILL may not end it while it
           * runs its handler.
           */

          printf("fork_test: ERROR %s: the child waits in its handler\n",
                 name);
          kill(pid, SIGKILL);
          ret = -1;
        }
    }

  sigaction(SIGUSR2, &oldusr2, NULL);
  sched_setscheduler(0, oldpolicy, &oldparam);
#ifdef CONFIG_SMP
  sched_setaffinity(0, sizeof(oldcpuset), &oldcpuset);
#endif

  if (ret == 0)
    {
      if (WIFEXITED(status) && WEXITSTATUS(status) == FORK_EARLYLATE)
        {
          printf("fork_test: %s: the child ran before the signal, "
                 "no result\n", name);
          ret = 1;
        }
      else if (!WIFEXITED(status) || WEXITSTATUS(status) != FORK_SIGEXIT)
        {
          printf("fork_test: ERROR %s: the child ended with status "
                 "0x%04x\n", name, status);
          ret = -1;
        }
    }

  return ret;
}

/****************************************************************************
 * Name: fork_early_test
 *
 * Description:
 *   A signal handler that runs in the child before fork() returns there,
 *   and the signal mask over fork().  SIGCHLD gets its default action for
 *   the time of the test (see fork_signal_test()).
 *
 ****************************************************************************/

static int fork_early_test(void)
{
  struct sigaction act;
  struct sigaction oldchld;
  sigset_t set;
  sigset_t oldset;
  pid_t pid;
  int status = 0;
  int ret = 0;

  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_DFL;
  sigaction(SIGCHLD, &act, &oldchld);

  /* exit() takes the lock of the exit functions in the handler */

  if (fork_early_case("exit", 0) < 0)
    {
      ret = -1;
    }

#ifndef CONFIG_DISABLE_ENVIRON
  /* getenv() takes the lock of the environment in the handler */

  setenv(FORK_EARLYVAR, "1", 1);
  if (fork_early_case("getenv", 1) < 0)
    {
      ret = -1;
    }

  unsetenv(FORK_EARLYVAR);
#endif

  /* fork() keeps the signal mask of the caller in the parent and the child */

  sigemptyset(&set);
  sigaddset(&set, SIGUSR2);
  sigprocmask(SIG_BLOCK, &set, &oldset);

  pid = fork();
  if (pid == 0)
    {
      sigprocmask(SIG_SETMASK, NULL, &set);
      _exit(sigismember(&set, SIGUSR2) == 1 &&
            sigismember(&set, SIGUSR1) == 0 ? FORK_SIGEXIT : 1);
    }

  sigprocmask(SIG_SETMASK, NULL, &set);
  if (sigismember(&set, SIGUSR2) != 1 || sigismember(&set, SIGUSR1) != 0)
    {
      printf("fork_test: ERROR fork() changed the mask of the parent\n");
      ret = -1;
    }

  if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
      WEXITSTATUS(status) != FORK_SIGEXIT)
    {
      printf("fork_test: ERROR The child did not get the mask of the "
             "caller: status 0x%04x\n", status);
      ret = -1;
    }

  sigprocmask(SIG_SETMASK, &oldset, NULL);
  sigaction(SIGCHLD, &oldchld, NULL);
  return ret;
}
#endif

#if !defined(CONFIG_DISABLE_PTHREAD) && defined(CONFIG_SCHED_WAITPID)
/****************************************************************************
 * Name: fork_semwaiter
 *
 * Description:
 *   A thread of the parent that waits on g_forksem.
 *
 ****************************************************************************/

static FAR void *fork_semwaiter(FAR void *arg)
{
  sem_wait(&g_forksem);
  g_forkwoken = 1;
  return NULL;
}

/****************************************************************************
 * Name: fork_waiter_test
 *
 * Description:
 *   fork() while a thread of the parent waits on a semaphore.  The copy of
 *   the semaphore in the child must not wake that thread: the child posts
 *   its copy and then takes it, and the thread of the parent wakes only on
 *   the post of the parent.  Returns 0 on success.
 *
 ****************************************************************************/

static int fork_waiter_test(void)
{
  pthread_t waiter;
  pid_t pid;
  int status;
  int ret = 0;
  int i;

  g_forkwoken = 0;
  sem_init(&g_forksem, 0, 0);
  if (pthread_create(&waiter, NULL, fork_semwaiter, NULL) != 0)
    {
      printf("fork_test: ERROR Failed to create the waiter\n");
      sem_destroy(&g_forksem);
      return -1;
    }

  /* Let the waiter block in sem_wait() */

  usleep(300 * 1000);

  pid = fork();
  if (pid == 0)
    {
      if (sem_post(&g_forksem) != 0 || sem_wait(&g_forksem) != 0)
        {
          printf("fork_test: ERROR Child could not use the copy of "
                 "a semaphore: %d\n", errno);
          _exit(1);
        }

      _exit(0);
    }
  else if (pid < 0)
    {
      printf("fork_test: ERROR fork() failed: %d\n", errno);
      sem_post(&g_forksem);
      pthread_join(waiter, NULL);
      sem_destroy(&g_forksem);
      return -1;
    }

  /* The child ends at once.  It waits for ever if its post woke the
   * thread of the parent.
   */

  for (i = 0; i < 30 && waitpid(pid, &status, WNOHANG) == 0; i++)
    {
      usleep(100 * 1000);
    }

  if (i >= 30)
    {
      printf("fork_test: ERROR Child waits on the copy of a semaphore\n");
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      ret = -1;
    }

  if (g_forkwoken)
    {
      /* The post of the child woke the thread of the parent.  Do not post:
       * the semaphore of the parent still has the thread in its list.
       */

      printf("fork_test: ERROR The post of the child woke a thread of "
             "the parent\n");
      pthread_join(waiter, NULL);
      return -1;
    }

  sem_post(&g_forksem);
  pthread_join(waiter, NULL);
  sem_destroy(&g_forksem);
  return ret;
}
#endif

#ifndef CONFIG_DISABLE_PTHREAD
/****************************************************************************
 * Name: fork_thread
 *
 * Description:
 *   A thread that is not the main task calls fork().  The child is a copy
 *   of this thread:  it runs on the copy of the stack of this thread, at
 *   the same address, and it has the TLS of this thread.
 *
 ****************************************************************************/

static FAR void *fork_thread(FAR void *arg)
{
  volatile int stackvar = FORK_STACKPARENT;
  int status = 0;
  pid_t pid;

  g_forkstackptr = &stackvar;
  errno = FORK_THREADERRNO;

  pid = fork();
  if (pid == 0)
    {
      if (errno != FORK_THREADERRNO)
        {
          printf("fork_test: ERROR Child of a thread has another TLS: "
                 "errno %d (expected %d)\n", errno, FORK_THREADERRNO);
          _exit(1);
        }

      *g_forkstackptr = FORK_STACKCHILD;
      if (stackvar != FORK_STACKCHILD)
        {
          printf("fork_test: ERROR Child of a thread runs on another "
                 "stack: wrote through %p, local at %p reads %d\n",
                 g_forkstackptr, &stackvar, stackvar);
          _exit(1);
        }

      _exit(0);
    }
  else if (pid < 0)
    {
      printf("fork_test: ERROR fork() in a thread failed: %d\n", errno);
      return (FAR void *)1;
    }

#ifdef CONFIG_SCHED_WAITPID
  /* ECHILD is no failure: see fork_test() */

  if (waitpid(pid, &status, 0) == pid &&
      (!WIFEXITED(status) || WEXITSTATUS(status) != 0))
    {
      printf("fork_test: ERROR Child of a thread failed, status 0x%04x\n",
             status);
      return (FAR void *)1;
    }
#else
  sleep(1);
#endif

  return NULL;
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fork_test
 *
 * Description:
 *   Verify the defining property of POSIX fork():  the child gets its own
 *   copy of the parent's memory, in both directions.  That is the exact
 *   opposite of the sharing vfork() gives.  Also verifies that none of
 *   vfork()'s restrictions apply.
 *
 ****************************************************************************/

int fork_test(void)
{
#ifndef CONFIG_DISABLE_PTHREAD
  pthread_t thread;
  FAR void *result;
#endif
  pid_t pid;
  int status = 0;
  int ret = 0;

  /* volatile so it is really in memory and the compare is not folded. */

  volatile int stackvar = FORK_STACKPARENT;

  printf("fork_test: Started\n");

#if !defined(CONFIG_DISABLE_PTHREAD) && defined(CONFIG_SCHED_WAITPID)
  /* A thread of the parent waits on a semaphore during fork() */

  if (fork_waiter_test() < 0)
    {
      ASSERT(false);
      return -1;
    }
#endif

  /* Publish its address before forking.  See g_forkstackptr. */

  g_forkstackptr = &stackvar;

  g_forkdata = 1;
  g_forkbss  = 1;

  g_forkheap = malloc(FORK_HEAPSIZE);
  if (g_forkheap == NULL)
    {
      printf("fork_test: ERROR Failed to allocate the heap probe\n");
      ASSERT(false);
      return -1;
    }

  memset(g_forkheap, FORK_PARENTMARK, FORK_HEAPSIZE);

  pid = fork();
  if (pid == 0)
    {
      /* The child's stack is at the parent's virtual addresses, so this
       * pointer names the child's own live local.  A relocated stack would
       * write into the copy of the parent's instead.
       */

      *g_forkstackptr = FORK_STACKCHILD;
      if (stackvar != FORK_STACKCHILD)
        {
          printf("fork_test: ERROR Child stack was relocated: wrote %d "
                 "through %p, local at %p reads %d\n",
                 FORK_STACKCHILD, g_forkstackptr, &stackvar, stackvar);
          _exit(1);
        }

      /* Returns from fork_child() and from this branch -- both illegal
       * for a vfork() child.
       */

      _exit(fork_child());
    }
  else if (pid < 0)
    {
      printf("fork_test: ERROR fork() failed: %d\n", errno);
      free(g_forkheap);
      ASSERT(false);
      return -1;
    }

  /* Parent runs concurrently:  write now, check isolation afterwards. */

  g_forkdata = 3;
  g_forkbss  = 3;
  memset(g_forkheap, FORK_PARENTMARK, FORK_HEAPSIZE);

#ifdef CONFIG_SCHED_WAITPID
  /* Wait for the child to be done before comparing memory.  waitpid() blocks
   * on a child that is still alive whether or not its exit status will be
   * retained, so this synchronises either way; ECHILD simply means the child
   * had already finished, which is just as good.  It is not a failure:
   * ostest_main() sets SA_NOCLDWAIT on SIGCHLD for the whole run, so an
   * exited child's status is not kept even where CONFIG_SCHED_CHILD_STATUS
   * is enabled.
   */

  if (waitpid(pid, &status, 0) != pid && errno != ECHILD)
    {
      printf("fork_test: ERROR waitpid() failed: %d\n", errno);
      free(g_forkheap);
      ASSERT(false);
      return -1;
    }
#else
  sleep(1);
#endif

  if (g_forkdata != 3 || g_forkbss != 3)
    {
      printf("fork_test: ERROR Parent saw the child's writes: "
             "data=%d bss=%d (expected 3, 3)\n", g_forkdata, g_forkbss);
      ret = -1;
    }

  if (g_forkheap[0] != FORK_PARENTMARK ||
      g_forkheap[FORK_HEAPSIZE - 1] != FORK_PARENTMARK)
    {
      printf("fork_test: ERROR Parent saw the child's heap writes\n");
      ret = -1;
    }

  /* The child wrote to the same stack address; the parent must not see it */

  if (stackvar != FORK_STACKPARENT)
    {
      printf("fork_test: ERROR Parent saw the child's stack write: "
             "%d (expected %d)\n", stackvar, FORK_STACKPARENT);
      ret = -1;
    }

#ifdef CONFIG_SCHED_WAITPID
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    {
      printf("fork_test: ERROR Child reported failure, status 0x%04x\n",
             status);
      ret = -1;
    }
#endif

  free(g_forkheap);
  g_forkheap = NULL;

#ifdef FORK_SIGNAL_TEST
  if (fork_signal_test() < 0)
    {
      ret = -1;
    }

  if (fork_early_test() < 0)
    {
      ret = -1;
    }
#endif

  /* The heap of the parent has no large free block during fork() */

  if (fork_fullheap_test() < 0)
    {
      ret = -1;
    }

#if !defined(CONFIG_DISABLE_PTHREAD) && defined(CONFIG_SCHED_WAITPID)
  /* Other threads of the parent use the heap during fork() */

  if (fork_heap_test() < 0)
    {
      ret = -1;
    }
#endif

  if (ret < 0)
    {
      ASSERT(false);
      return ret;
    }

  printf("fork_test: Parent and child had independent memory\n");

#ifndef CONFIG_DISABLE_PTHREAD
  /* fork() from a thread that is not the main task */

  if (pthread_create(&thread, NULL, fork_thread, NULL) != 0)
    {
      printf("fork_test: ERROR pthread_create() failed\n");
      ASSERT(false);
      return -1;
    }

  pthread_join(thread, &result);
  if (result != NULL)
    {
      ASSERT(false);
      return -1;
    }

  printf("fork_test: The child of a thread had the stack of the thread\n");
#endif

  return 0;
}
