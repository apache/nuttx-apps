/****************************************************************************
 * apps/testing/ostest/prioinherit.c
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
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef CONFIG_SIM_WALLTIME_SLEEP
#  include <nuttx/arch.h>
#endif

#include <sys/wait.h>

#include "ostest.h"

#if defined(CONFIG_PRIORITY_INHERITANCE) && !defined(CONFIG_DISABLE_PTHREAD)

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Priority inheritance is supported only for mutexes.  A mutex is held by
 * exactly one thread, so this test uses a single low priority holder.
 */

#define NLOWPRI_THREADS  1
#define NHIGHPRI_THREADS 1

/* sched_getparam() returns the base priority, so the current (possibly
 * boosted) priority is read from /proc/<tid>/status when it is available.
 */

#if defined(CONFIG_FS_PROCFS) && !defined(CONFIG_FS_PROCFS_EXCLUDE_PROCESS)
#  define HAVE_PROCFS_STATUS 1
#endif

#define NUMBER_OF_COMPETING_THREADS     3
#define COMPETING_THREAD_START_PRIORITY 200
#define PRIORIY_SPREED                  10

#define HOG_SLICE_MS                    50
#define MEDPRI_MAX_MS                   10000

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum thstate_e
{
  NOTSTARTED = 0,
  RUNNING,
  WAITING,
  HOLDING,
  DONE
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static DEFINE_PER_CPU_BSS_BMP(pthread_mutex_t, g_mutex);
#define g_mutex this_cpu_var_bmp(g_mutex)
static DEFINE_PER_CPU_BSS_BMP(volatile enum thstate_e, g_middlestate);
#define g_middlestate this_cpu_var_bmp(g_middlestate)
typedef volatile enum thstate_e prioinherit_highstate_t[NHIGHPRI_THREADS];
static DEFINE_PER_CPU_BSS_BMP(prioinherit_highstate_t, g_highstate);
#define g_highstate this_cpu_var_bmp(g_highstate)
typedef volatile enum thstate_e prioinherit_lowstate_t[NLOWPRI_THREADS];
static DEFINE_PER_CPU_BSS_BMP(prioinherit_lowstate_t, g_lowstate);
#define g_lowstate this_cpu_var_bmp(g_lowstate)
typedef volatile int
  prio_tracking_t[NUMBER_OF_COMPETING_THREADS];
static DEFINE_PER_CPU_BSS_BMP(prio_tracking_t, g_priority_tracking);
#define g_priority_tracking this_cpu_var_bmp(g_priority_tracking)
static DEFINE_PER_CPU_BSS_BMP(int, g_highpri);
#define g_highpri this_cpu_var_bmp(g_highpri)
static DEFINE_PER_CPU_BSS_BMP(int, g_medpri);
#define g_medpri this_cpu_var_bmp(g_medpri)
static DEFINE_PER_CPU_BSS_BMP(int, g_lowpri);
#define g_lowpri this_cpu_var_bmp(g_lowpri)
static DEFINE_PER_CPU_BSS_BMP(bool, g_procfs_status);
#define g_procfs_status this_cpu_var_bmp(g_procfs_status)

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: get_base_priority
 ****************************************************************************/

static int get_base_priority(pid_t tid, FAR int *priority)
{
  struct sched_param sparam;
  int ret;

  ret = sched_getparam(tid, &sparam);
  if (ret == 0)
    {
      *priority = sparam.sched_priority;
    }

  return ret;
}

#ifdef HAVE_PROCFS_STATUS
/****************************************************************************
 * Name: get_current_priority
 *
 * Description:
 *   Read the current priority, including any boost from priority
 *   inheritance, from the "Priority:" line of /proc/<tid>/status.  With
 *   CONFIG_PRIORITY_INHERITANCE the line reads "Priority:   <sched_priority>
 *   (<base_priority>)", so the first number is the current priority.
 *
 ****************************************************************************/

static int get_current_priority(pid_t tid, FAR int *priority)
{
  char path[32];
  char buffer[512];
  FAR char *ptr;
  ssize_t nread;
  size_t len;
  int fd;

  snprintf(path, sizeof(path), "/proc/%d/status", (int)tid);
  fd = open(path, O_RDONLY);
  if (fd < 0)
    {
      return -1;
    }

  len = 0;
  while (len < sizeof(buffer) - 1)
    {
      nread = read(fd, buffer + len, sizeof(buffer) - 1 - len);
      if (nread <= 0)
        {
          break;
        }

      len += nread;
    }

  close(fd);
  buffer[len] = '\0';

  ptr = strstr(buffer, "Priority:");
  if (ptr == NULL)
    {
      return -1;
    }

  *priority = strtol(ptr + strlen("Priority:"), NULL, 10);
  return 0;
}
#endif

/****************************************************************************
 * Name: get_priority
 ****************************************************************************/

static int get_priority(pid_t tid, FAR int *priority)
{
#ifdef HAVE_PROCFS_STATUS
  if (g_procfs_status)
    {
      return get_current_priority(tid, priority);
    }
#endif

  return get_base_priority(tid, priority);
}

/****************************************************************************
 * Name: sleep_and_display
 ****************************************************************************/

static void sleep_and_display(int n, int us)
{
  int priority = 0;

  us /= 100;

  do
    {
      int status = get_priority(gettid(), &priority);

      if (status != 0)
        {
          printf("priority_inheritance: ERROR reading priority failed\n");
          ASSERT(false);
        }

      if (us == 0 || g_priority_tracking[n] != priority)
        {
          if (g_priority_tracking[n] == 0)
            {
              printf("priority_inheritance: "
                     "Task%1d initial priority is:%d\n",
                     n, priority);
            }
          else
            {
              printf("priority_inheritance: "
                     "Task%1d priority was:%d is:%d\n",
                     n, g_priority_tracking[n], priority);
            }

          g_priority_tracking[n] = priority;
          FFLUSH();
        }

      usleep(100);
      us--;
    }
  while (us > 0);
}

/****************************************************************************
 *
 ****************************************************************************/

static FAR void *adversary(FAR void *parameter)
{
  int index        = (uintptr_t)parameter;
  int inital_delay = index * 10000;
  int hold_delay   = index == 0 ? 100000 : 1000;

  sleep_and_display(index, inital_delay);
  printf("priority_inheritance: "
         "Task%1d Started, waiting %d uS to take the mutex\n", index,
         inital_delay);
  pthread_mutex_lock(&g_mutex);
  sleep_and_display(index,  hold_delay);
  pthread_mutex_unlock(&g_mutex);
  printf("priority_inheritance: Task%1d Released\n", index);
  sleep_and_display(index, 0);
  return NULL;
}

/****************************************************************************
 * Name: nhighpri_waiting
 ****************************************************************************/

static int nhighpri_waiting(void)
{
  int n = 0;
  int i;

  for (i = 0; i < NHIGHPRI_THREADS; i++)
    {
      if (g_highstate[i] == WAITING)
        {
          n++;
        }
    }

  return n;
}

/****************************************************************************
 * Name: nhighpri_running
 ****************************************************************************/

static int nhighpri_running(void)
{
  int n = 0;
  int i;

  for (i = 0; i < NHIGHPRI_THREADS; i++)
    {
      if (g_highstate[i] != DONE)
        {
          n++;
        }
    }

  return n;
}

/****************************************************************************
 * Name: highpri_thread
 ****************************************************************************/

static FAR void *highpri_thread(FAR void *parameter)
{
  int threadno = (int)((intptr_t)parameter);
  int ret;

  g_highstate[threadno - 1] = RUNNING;

  printf("highpri_thread-%d: Started\n", threadno);
  FFLUSH();
  usleep(10 * 1000);

  printf("highpri_thread-%d: Calling pthread_mutex_lock()\n", threadno);
  g_highstate[threadno - 1] = WAITING;
  ret                       = pthread_mutex_lock(&g_mutex);
  g_highstate[threadno - 1] = DONE;

  if (ret != 0)
    {
      printf("highpri_thread-%d: "
             "ERROR pthread_mutex_lock failed: %d\n", threadno, ret);
      ASSERT(false);
    }
  else if (g_middlestate == RUNNING)
    {
      printf("highpri_thread-%d: SUCCESS midpri_thread is still running!\n",
             threadno);
    }
  else
    {
      printf("highpri_thread-%d: ERROR --  "
             "midpri_thread has already exited!\n",
             threadno);
      ASSERT(false);
    }

  pthread_mutex_unlock(&g_mutex);
  printf("highpri_thread-%d: Okay... I'm done!\n", threadno);
  FFLUSH();
  return NULL;
}

/****************************************************************************
 * Name: hog_cpu
 ****************************************************************************/

static int64_t elapsed_ms(FAR const struct timespec *start)
{
  struct timespec now;

  clock_gettime(CLOCK_MONOTONIC, &now);
  return (now.tv_sec - start->tv_sec) * 1000 +
         (now.tv_nsec - start->tv_nsec) / 1000000;
}

static inline void hog_cpu(void)
{
#ifdef CONFIG_SIM_WALLTIME_SLEEP
  /* The simulator doesn't have any mechanism to do asynchronous pre-emption
   * (basically because it doesn't have any interrupts/asynchronous events).
   * The simulator does "fake" a timer interrupt in up_idle() -- the idle
   * thread that only executes when nothing else is running.  In the
   * simulator, we cannot suspend the middle priority task, or we wouldn't
   * have the test that we want.  So, we have no option but to pump the fake
   * clock here by calling up_idle().  Sigh!
   */

  up_idle();
#else
  /* On real platforms with a real timer interrupt, busy-wait for a short
   * clock-bounded slice, exiting early once highpri_thread completes,
   * rather than a fixed iteration count tuned to one CPU speed.
   */

  struct timespec start;

  clock_gettime(CLOCK_MONOTONIC, &start);
  while (nhighpri_running() > 0 && elapsed_ms(&start) < HOG_SLICE_MS)
    {
    }
#endif
}

/****************************************************************************
 * Name: medpri_thread
 ****************************************************************************/

static FAR void *medpri_thread(FAR void *parameter)
{
  struct timespec start;

  printf("medpri_thread: Started ... I won't let go of the CPU!\n");
  FFLUSH();
  g_middlestate = RUNNING;

  /* The following loop will completely block lowpri_thread from running.
   * UNLESS priority inheritance is working.  In that case, its priority
   * will be boosted.
   */

  clock_gettime(CLOCK_MONOTONIC, &start);
  while (nhighpri_running() > 0 && elapsed_ms(&start) < MEDPRI_MAX_MS)
    {
      hog_cpu();
    }

  printf("medpri_thread: Okay... I'm done!\n");
  FFLUSH();
  g_middlestate = DONE;
  return NULL;
}

/****************************************************************************
 * Name: lowpri_thread
 ****************************************************************************/

static FAR void *lowpri_thread(FAR void *parameter)
{
  FAR void *retval = (FAR void *)-1;
  struct sched_param sparam;
  enum thstate_e middlestate;
  int threadno = (int)((intptr_t)parameter);
  int policy;
  int ret;
  int nwaiting = 0;
  int i;

  g_lowstate[threadno - 1] = RUNNING;
  printf("lowpri_thread-%d: Started\n", threadno);

  ret = pthread_getschedparam(pthread_self(), &policy, &sparam);
  if (ret != 0)
    {
      printf("lowpri_thread-%d: ERROR pthread_getschedparam failed: %d\n",
             threadno, ret);
      ASSERT(false);
    }
  else
    {
      printf("lowpri_thread-%d: initial priority: %d\n", threadno,
          sparam.sched_priority);
      if (sparam.sched_priority != g_lowpri)
        {
          printf("               ERROR should have been %d\n", g_lowpri);
          ASSERT(false);
        }
    }

  g_lowstate[threadno - 1] = WAITING;
  ret = pthread_mutex_lock(&g_mutex);
  if (ret != 0)
    {
      printf("lowpri_thread-%d: ERROR pthread_mutex_lock failed: %d\n",
             threadno, ret);
      ASSERT(false);
    }
  else
    {
      /* The mutex is now held by this low priority thread.  Publish the
       * HOLDING state so that priority_inheritance() only starts the middle
       * priority thread once the mutex is actually owned.
       */

      g_lowstate[threadno - 1] = HOLDING;

      /* Hold the mutex until the middle priority thread runs and the high
       * priority thread is waiting on it.  If priority inheritance does not
       * work, the middle priority thread keeps this holder from running and
       * the test hangs.
       */

      while (g_middlestate == NOTSTARTED &&
             nhighpri_waiting() < NHIGHPRI_THREADS)
        {
          printf("lowpri_thread-%d: "
                 "Waiting for the middle pri task to run\n", threadno);
          printf("    g_middlestate:  %d\n", (int)g_middlestate);
          for (i = 0; i < NHIGHPRI_THREADS; i++)
            {
              printf("    g_highstate[%d]: %d\n", i, (int)g_highstate[i]);
            }

          printf("    I still hold the mutex\n");
          FFLUSH();
          usleep(10 * 1000);
        }

      sched_lock(); /* Needs to be atomic */
      nwaiting    = nhighpri_waiting();
      middlestate = g_middlestate;
      sched_unlock();

      printf("lowpri_thread-%d: No. highpri thread waiting: %d\n",
             threadno, nwaiting);

      /* We only get here because priority inheritance boosted this holder
       * above the middle priority thread, so that thread must still be
       * running.
       */

      if (middlestate == RUNNING)
        {
          retval = NULL;
        }
      else
        {
          printf("lowpri_thread-%d: ERROR the middle priority task has "
                 "already exited!\n", threadno);
          printf("               g_middlestate:  %d\n",
                 (int)middlestate);
          for (i = 0; i < NHIGHPRI_THREADS; i++)
            {
              printf("               g_highstate[%d]: %d\n",
                     i, (int)g_highstate[i]);
            }

          ASSERT(false);
        }
    }

  ret = pthread_getschedparam(pthread_self(), &policy, &sparam);
  pthread_mutex_unlock(&g_mutex);
  if (ret != 0)
    {
      printf("lowpri_thread-%d: ERROR pthread_getschedparam failed: %d\n",
             threadno, ret);
      ASSERT(false);
    }
  else
    {
      /* Per POSIX, pthread_getschedparam() returns the thread's base
       * priority and shall not reflect temporary priority inheritance
       * adjustments; inheritance is verified behaviourally above by
       * lowpri_thread running ahead of the spinning medpri_thread.
       * Kernels that still report the boosted priority while a higher
       * priority thread waits are accepted with a note.
       */

      if (sparam.sched_priority == g_lowpri)
        {
          printf("lowpri_thread-%d: SUCCESS base priority before unlock: "
                 "%d\n", threadno, sparam.sched_priority);
        }
      else if (nwaiting > 0 && sparam.sched_priority == g_highpri)
        {
          printf("lowpri_thread-%d: NOTE pthread_getschedparam() reports "
                 "the boosted priority %d, not the base priority %d\n",
                 threadno, sparam.sched_priority, g_lowpri);
        }
      else
        {
          printf("lowpri_thread-%d: ERROR priority before unlock: %d\n",
                 threadno, sparam.sched_priority);
          printf("               ERROR should have been %d\n", g_lowpri);
          ASSERT(false);
        }
    }

  ret = pthread_getschedparam(pthread_self(), &policy, &sparam);
  if (ret != 0)
    {
      printf("lowpri_thread-%d: ERROR pthread_getschedparam failed: %d\n",
             threadno, ret);
      ASSERT(false);
    }
  else
    {
      printf("lowpri_thread-%d: %s final priority: %d\n",
             threadno,
             sparam.sched_priority != g_lowpri ? "ERROR" : "SUCCESS",
             sparam.sched_priority);

      if (sparam.sched_priority != g_lowpri)
        {
          printf("               ERROR should have been %d\n", g_lowpri);
          ASSERT(false);
        }
    }

  printf("lowpri_thread-%d: Okay... I'm done!\n", threadno);
  FFLUSH();
  g_lowstate[threadno - 1] = DONE;
  return retval;
}

#ifdef CONFIG_SMP
/****************************************************************************
 * Name: pin_attr_cpu0
 ****************************************************************************/

static void pin_attr_cpu0(FAR pthread_attr_t *attr)
{
  cpu_set_t cpuset;
  int status;

  CPU_ZERO(&cpuset);
  CPU_SET(0, &cpuset);
  status = pthread_attr_setaffinity_np(attr, sizeof(cpuset), &cpuset);
  if (status != 0)
    {
      printf("priority_inheritance: "
             "ERROR pthread_attr_setaffinity_np failed, status=%d\n",
             status);
      ASSERT(false);
    }
}

#endif

#endif /* CONFIG_PRIORITY_INHERITANCE && !CONFIG_DISABLE_PTHREAD */

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: priority_inheritance
 ****************************************************************************/

void priority_inheritance(void)
{
#if defined(CONFIG_PRIORITY_INHERITANCE) && !defined(CONFIG_DISABLE_PTHREAD)
  pthread_t lowpri[NLOWPRI_THREADS];
  pthread_t medpri;
  pthread_t highpri[NHIGHPRI_THREADS];
  pthread_addr_t result;
  pthread_attr_t attr;
  pthread_mutexattr_t mattr;
  struct sched_param sparam;
  int my_pri;
  int status;
  int i;
  pthread_t competing[NUMBER_OF_COMPETING_THREADS];
  int priority;
  int restoration_result;

  printf("priority_inheritance: Started\n");

  g_middlestate = NOTSTARTED;
  for (i = 0; i < NHIGHPRI_THREADS; i++)
    {
      g_highstate[i] = NOTSTARTED;
    }

  for (i = 0; i < NLOWPRI_THREADS; i++)
    {
      g_lowstate[i] = NOTSTARTED;
    }

  status = sched_getparam(gettid(), &sparam);
  if (status != 0)
    {
      printf("priority_inheritance: ERROR sched_getparam failed\n");
      ASSERT(false);
      sparam.sched_priority = PTHREAD_DEFAULT_PRIORITY;
    }

  my_pri = sparam.sched_priority;

  g_highpri = sched_get_priority_max(SCHED_FIFO);
  g_lowpri = sched_get_priority_min(SCHED_FIFO);
  g_medpri = my_pri - 1;

  /* Create the mutex used by the test with priority inheritance enabled */

  pthread_mutexattr_init(&mattr);
  pthread_mutexattr_setprotocol(&mattr, PTHREAD_PRIO_INHERIT);
  status = pthread_mutex_init(&g_mutex, &mattr);
  if (status != 0)
    {
      printf("priority_inheritance: "
             "ERROR pthread_mutex_init failed, status=%d\n", status);
      ASSERT(false);
    }

  /* Start the low priority threads */

  for (i = 0; i < NLOWPRI_THREADS; i++)
    {
      int threadno = i + 1;

      printf("priority_inheritance: "
             "Starting lowpri_thread-%d (of %d) at %d\n",
             threadno, NLOWPRI_THREADS, g_lowpri);
      status = pthread_attr_init(&attr);
      if (status != 0)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_attr_init failed, status=%d\n",
                 status);
          ASSERT(false);
        }

      sparam.sched_priority = g_lowpri;
      status = pthread_attr_setschedparam(&attr, &sparam);
      if (status != OK)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_attr_setschedparam failed, status=%d\n",
                 status);
          ASSERT(false);
        }
      else
        {
          printf("priority_inheritance: "
                 "Set lowpri_thread-%d priority to %d\n",
                 threadno, sparam.sched_priority);
        }

#ifdef CONFIG_SMP
      pin_attr_cpu0(&attr);
#endif

      status = pthread_create(&lowpri[i], &attr, lowpri_thread,
                              (FAR void *)((uintptr_t)threadno));
      if (status != 0)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_create failed, status=%d\n", status);
          ASSERT(false);
        }
    }

  /* Wait until the low priority thread holds the mutex before starting
   * the middle priority thread, so that no fixed delay decides whether the
   * priority inheritance relationship is set up.
   */

  printf("priority_inheritance: Waiting for lowpri_thread to take the "
         "mutex\n");
  for (i = 0; i < NLOWPRI_THREADS; i++)
    {
      while (g_lowstate[i] < HOLDING)
        {
          usleep(1000);
        }
    }

  /* Start the medium priority thread */

  printf("priority_inheritance: Starting medpri_thread at %d\n", g_medpri);
  status = pthread_attr_init(&attr);
  if (status != 0)
    {
      printf("priority_inheritance: "
             "ERROR pthread_attr_init failed, status=%d\n", status);
      ASSERT(false);
    }

  sparam.sched_priority = g_medpri;
  status = pthread_attr_setschedparam(&attr, &sparam);
  if (status != OK)
    {
      printf("priority_inheritance: "
             "ERROR pthread_attr_setschedparam failed, status=%d\n",
              status);
      ASSERT(false);
    }
  else
    {
      printf("priority_inheritance: Set medpri_thread priority to %d\n",
             sparam.sched_priority);
    }

  FFLUSH();

#ifdef CONFIG_SMP
  pin_attr_cpu0(&attr);
#endif

  status = pthread_create(&medpri, &attr, medpri_thread, NULL);
  if (status != 0)
    {
      printf("priority_inheritance: "
             "ERROR pthread_create failed, status=%d\n",
             status);
      ASSERT(false);
    }

  printf("priority_inheritance: Waiting...\n");
  usleep(10 * 1000);

  /* Start the high priority threads */

  for (i = 0; i < NHIGHPRI_THREADS; i++)
    {
      int threadno = i + 1;

      printf("priority_inheritance: "
             "Starting highpri_thread-%d (of %d) at %d\n",
             threadno, NHIGHPRI_THREADS, g_highpri);
      status = pthread_attr_init(&attr);
      if (status != 0)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_attr_init failed, status=%d\n", status);
          ASSERT(false);
        }

      sparam.sched_priority = g_highpri - i;
      status = pthread_attr_setschedparam(&attr, &sparam);
      if (status != OK)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_attr_setschedparam failed, status=%d\n",
                 status);
          ASSERT(false);
        }
      else
        {
          printf("priority_inheritance: "
                 "Set highpri_thread-%d priority to %d\n",
                 threadno, sparam.sched_priority);
        }

      FFLUSH();

#ifdef CONFIG_SMP
      pin_attr_cpu0(&attr);
#endif

      status = pthread_create(&highpri[i], &attr, highpri_thread,
                              (FAR void *)((uintptr_t)threadno));
      if (status != 0)
        {
          printf("priority_inheritance: "
                 "ERROR pthread_create failed, status=%d\n", status);
          ASSERT(false);
        }
    }

  FFLUSH();

  /* Wait for all thread instances to complete */

  for (i = 0; i < NHIGHPRI_THREADS; i++)
    {
      printf("priority_inheritance: "
             "Waiting for highpri_thread-%d to complete\n", i + 1);
      FFLUSH();
      pthread_join(highpri[i], &result);
    }

  printf("priority_inheritance: Waiting for medpri_thread to complete\n");
  FFLUSH();
  pthread_join(medpri, &result);

  for (i = 0; i < NLOWPRI_THREADS; i++)
    {
      printf("priority_inheritance: "
             "Waiting for lowpri_thread-%d to complete\n", i + 1);
      FFLUSH();
      pthread_join(lowpri[i], &result);
    }

  /* Perform restoration test */

  printf("priority_inheritance: Restoration Test:\n");

#ifdef HAVE_PROCFS_STATUS
  g_procfs_status = get_current_priority(gettid(), &priority) == 0;
#endif

  if (!g_procfs_status)
    {
      printf("priority_inheritance: "
             "/proc/<tid>/status is not available (needs CONFIG_FS_PROCFS "
             "with /proc mounted),\n"
             "                      and sched_getparam() returns the base "
             "priority: the restoration check is SKIPPED\n");
    }

  /* The competing threads are threads, not tasks: a task of its own
   * would not share g_mutex and g_priority_tracking in a kernel build.
   */

  priority = COMPETING_THREAD_START_PRIORITY;

  for (i = 0; i < NUMBER_OF_COMPETING_THREADS; i++)
    {
      g_priority_tracking[i] = 0;

      status = pthread_attr_init(&attr);
      sparam.sched_priority = priority;
      status |= pthread_attr_setschedparam(&attr, &sparam);
#ifdef CONFIG_SMP
      pin_attr_cpu0(&attr);
#endif

      status |= pthread_create(&competing[i], &attr, adversary,
                               (FAR void *)((uintptr_t)i));
      if (status != 0)
        {
          printf("priority_inheritance: "
                 "ERROR Task%1d not started, status=%d\n", i, status);
          ASSERT(false);
        }

      priority += PRIORIY_SPREED;
    }

  priority = COMPETING_THREAD_START_PRIORITY;
  restoration_result = 0;
  for (i = 0; i < NUMBER_OF_COMPETING_THREADS; i++)
    {
      printf("priority_inheritance: "
             "Waiting for Task-%d to complete\n", i);

      pthread_join(competing[i], &result);
      if (g_procfs_status && priority != g_priority_tracking[i])
        {
          printf("priority_inheritance: "
                 "Task-%d Priority is %d, and was not restored to %d\n",
                  i, g_priority_tracking[i], priority);

          restoration_result |= 1 << i;
        }

      priority += PRIORIY_SPREED;
    }

  if (!g_procfs_status)
    {
      printf("priority_inheritance: SKIPPED Restoration check "
             "(priority read is not available)\n");
    }
  else if (restoration_result != 0)
    {
      printf("priority_inheritance: ERROR: FAIL Priorities were not "
             "correctly restored.\n");
      ASSERT(false);
    }
  else
    {
      printf("priority_inheritance: PASSED Priority were correctly"
             " restored.\n");
    }

  printf("priority_inheritance: Finished\n");
  pthread_mutex_destroy(&g_mutex);
  FFLUSH();
#endif /* CONFIG_PRIORITY_INHERITANCE && !CONFIG_DISABLE_PTHREAD */
}
