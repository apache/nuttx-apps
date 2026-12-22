/****************************************************************************
 * apps/testing/ostest/cpu_call.c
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
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>

#include <nuttx/hrtimer.h>
#include <nuttx/nuttx.h>

#include <nuttx/sched.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define CPU_CALL_STRESS_THREADS    CONFIG_NCPUS
#define CPU_CALL_STRESS_LOOPS      500
#define CPU_CALL_STRESS_TIMEOUT_MS 600000

#if defined(CONFIG_SMP) && defined(CONFIG_BUILD_FLAT)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct cpu_call_interrupt_s
{
  hrtimer_t  timer;
  cpu_set_t  cpuset;
  sem_t     *sem;
};

struct cpu_call_stress_s
{
  hrtimer_t      timer;
  cpu_set_t      cpuset;
  volatile bool  done;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct cpu_call_data_s g_call_data;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int cpu_call_func(void *arg)
{
  FAR sem_t *psem = arg;

  sem_post(psem);
  return OK;
}

static uint64_t cpu_call_stress_timeout(FAR const hrtimer_t *timer,
                                        uint64_t expired)
{
  FAR struct cpu_call_stress_s *stress =
    container_of(timer, struct cpu_call_stress_s, timer);

  if (!stress->done)
    {
      ASSERT(false);
    }

  return 0;
}

static void *cpu_call_stress_thread(FAR void *arg)
{
  FAR struct cpu_call_stress_s *stress = arg;
  sem_t sem;
  int i;

  if (sem_init(&sem, 0, 0) != 0)
    {
      ASSERT(false);
    }

  for (i = 0; i < CPU_CALL_STRESS_LOOPS; i++)
    {
      nxsem_reset(&sem, 0);
      nxsched_cpu_call(stress->cpuset, cpu_call_func, &sem);
    }

  sem_destroy(&sem);
  return NULL;
}

static void cpu_call_stress_test(void)
{
  struct cpu_call_stress_s stress;
  pthread_t threads[CPU_CALL_STRESS_THREADS];
  int i;

  CPU_ZERO(&stress.cpuset);
  if (sched_getaffinity(0, sizeof(stress.cpuset), &stress.cpuset) < 0)
    {
      ASSERT(false);
    }

  printf("cpu_call_stress: start\n");
  stress.done = false;
  hrtimer_init(&stress.timer);
  hrtimer_start(&stress.timer, cpu_call_stress_timeout,
                (uint64_t)CPU_CALL_STRESS_TIMEOUT_MS * NSEC_PER_MSEC,
                HRTIMER_MODE_REL);

  for (i = 0; i < CPU_CALL_STRESS_THREADS; i++)
    {
      if (pthread_create(&threads[i], NULL,
                         cpu_call_stress_thread, &stress) != 0)
        {
          ASSERT(false);
        }
    }

  for (i = 0; i < CPU_CALL_STRESS_THREADS; i++)
    {
      if (pthread_join(threads[i], NULL) != 0)
        {
          ASSERT(false);
        }
    }

  stress.done = true;
  hrtimer_cancel(&stress.timer);
  printf("cpu_call_stress: done\n");
}

static uint64_t cpu_call_interrupt_cb(FAR const hrtimer_t *timer,
                                      uint64_t expired)
{
  FAR struct cpu_call_interrupt_s *interrupt =
    container_of(timer, struct cpu_call_interrupt_s, timer);

  nxsched_cpu_call_init(&g_call_data, cpu_call_func, interrupt->sem);
  nxsched_cpu_call_async(interrupt->cpuset, &g_call_data);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void cpu_call_test(void)
{
  struct cpu_call_data_s call_data;
  struct cpu_call_interrupt_s interrupt;
  sem_t sem;
  int cpucnt;
  int cpu;
  int value;
  int status;
  printf("cpu_call_test: Test start\n");

  sem_init(&sem, 0, 0);
  nxsched_cpu_call_init(&call_data, cpu_call_func, &sem);

  for (cpu = 0; cpu < CPU_SETSIZE; cpu++)
    {
      printf("cpu_call_test: Call cpu %d, nowait\n", cpu);

      nxsched_cpu_call_single_async(cpu, &call_data);

      status = sem_wait(&sem);
      if (status != 0)
        {
          printf("cpu_call_test: Check cpu call error\n");
          ASSERT(false);
        }

      printf("cpu_call_test: Call cpu %d, wait\n", cpu);

      nxsched_cpu_call_single(cpu, cpu_call_func, &sem);

      sem_getvalue(&sem, &value);
      if (value != 1)
        {
          printf("cpu_call_test: Check cpu call wait error\n");
          ASSERT(false);
        }

      nxsem_reset(&sem, 0);
    }

  printf("cpu_call_test: Call multi cpu, nowait\n");

  sched_getaffinity(0, sizeof(interrupt.cpuset), &interrupt.cpuset);
  cpucnt = CPU_COUNT(&interrupt.cpuset);

  nxsched_cpu_call_async(interrupt.cpuset, &call_data);

  for (cpu = 0; cpu < cpucnt; cpu++)
    {
      status = sem_wait(&sem);
      if (status != 0)
        {
          printf("cpu_call_test: Check cpu call error\n");
          ASSERT(false);
        }
    }

  printf("cpu_call_test: Call in interrupt, wait\n");

  interrupt.sem = &sem;
  hrtimer_init(&interrupt.timer);
  hrtimer_start(&interrupt.timer, cpu_call_interrupt_cb, 0,
                HRTIMER_MODE_REL);
  for (cpu = 0; cpu < cpucnt; cpu++)
    {
      status = sem_wait(&sem);
      if (status != 0)
        {
          printf("cpu_call_test: cpu call in interrupt error\n");
          ASSERT(false);
        }
    }

  hrtimer_cancel(&interrupt.timer);

  printf("cpu_call_test: Call multi cpu, wait\n");

  nxsched_cpu_call(interrupt.cpuset, cpu_call_func, &sem);

  sem_getvalue(&sem, &value);
  if (value != cpucnt)
    {
      printf("cpu_call_test: Check cpu call wait error\n");
      ASSERT(false);
    }

  sem_destroy(&sem);

  cpu_call_stress_test();

  printf("cpu_call_test: Test success\n");
}
#endif
