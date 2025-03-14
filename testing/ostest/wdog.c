/****************************************************************************
 * apps/testing/ostest/wdog.c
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
#include <nuttx/arch.h>
#include <nuttx/wdog.h>
#include <nuttx/spinlock.h>

#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define WDOGTEST_RAND_ITER           1024
#define WDOGTEST_THREAD_NR           (CPU_SETSIZE * 4)
#define WDOGTEST_TOLERENT_TICK       10
#define WDOGTEST_CRITSECT_ITER       1000

#define wdtest_assert(x)             _ASSERT(x, __FILE__, __LINE__, #x)

#define wdtest_printf(...)           printf(__VA_ARGS__)

/* All delays in this test stay below 2^32 ns, so keep the division in
 * the macro 32-bit: a 64-bit division would pull the division library
 * into the image.
 */

#define wdtest_delay(delay_ns)       usleep((uint32_t)(delay_ns) / 1000 + 1)

/****************************************************************************
 * Private Type
 ****************************************************************************/

typedef struct wdtest_param_s
{
  FAR struct wdog_s *wdog;
  clock_t            interval;
  uint64_t           callback_cnt;
  clock_t            triggered_tick;
  volatile uint8_t   state;
} wdtest_param_t;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef CONFIG_BUILD_FLAT
static void wdtest_callback(wdparm_t param)
{
  FAR wdtest_param_t *wdtest_param = (FAR wdtest_param_t *)param;

  /* Record the system tick at which the callback was triggered */

  wdtest_param->triggered_tick  = clock_systime_ticks();

  /* Increment the callback count */

  wdtest_param->callback_cnt   += 1;
}

static void wdtest_checkdelay(clock_t diff, clock_t delay_tick)
{
  /* Ensure the watchdog trigger time is not earlier than expected. */

  wdtest_assert(diff - delay_tick >= 0);

  /* If the timer latency exceeds the tolerance, print a warning. */

  if (diff - delay_tick > WDOGTEST_TOLERENT_TICK)
    {
      wdtest_printf("WARNING: wdog latency ticks %lld "
                    "(> %u may indicate timing error)\n",
                    (long long)diff - delay_tick,
                    WDOGTEST_TOLERENT_TICK);
    }
}

static void wdtest_once(FAR struct wdog_s *wdog, FAR wdtest_param_t *param,
                        clock_t delay_ns)
{
  uint64_t   cnt;
  clock_t    diff;
  clock_t    wdset_tick;
  irqstate_t flags;
  clock_t    delay_tick = NSEC2TICK(delay_ns);

  wdtest_printf("wdtest_once %lld ns\n", (long long)delay_ns);

  /* Save the current callback count. */

  cnt        = param->callback_cnt;

  /* Enter a critical section to prevent interruptions. */

  flags = up_irq_save();
  sched_lock();

  /* Record the current system tick before setting the watchdog. */

  wdset_tick = clock_systime_ticks();

  wdtest_assert(wd_start(wdog, delay_tick, wdtest_callback,
                         (wdparm_t)param) == OK);

  up_irq_restore(flags);
  sched_unlock();

  /* Wait until the callback is triggered exactly once. */

  while (cnt + 1 != param->callback_cnt)
    {
      wdtest_delay(delay_ns);
    }

  /* Check if the delay is within the acceptable tolerance. */

  diff = param->triggered_tick - wdset_tick;

  wdtest_checkdelay(diff, delay_tick);
}

static void wdtest_rand(FAR struct wdog_s *wdog, FAR wdtest_param_t *param,
                        clock_t rand_ns)
{
  uint64_t   cnt;
  int        idx;
  clock_t    delay_ns;
  clock_t    wdset_tick;
  clock_t    delay_tick;
  clock_t    diff;
  irqstate_t flags = 0;

  /* Perform multiple iterations with random delays. */

  for (idx = 0; idx < WDOGTEST_RAND_ITER; idx++)
    {
      cnt = param->callback_cnt;

      /* Generate a random delay within the specified range.  rand_ns is
       * a small positive range bound, so keep the modulo 32-bit like the
       * wdtest_delay() division.
       */

      delay_ns = rand() % (int)rand_ns;
      delay_tick = NSEC2TICK(delay_ns);

      /* Enter critical section if the callback count is odd. */

      if (cnt % 2)
        {
          flags = up_irq_save();
          sched_lock();
        }

      wdset_tick = clock_systime_ticks();
      wdtest_assert(wd_start(wdog, delay_tick, wdtest_callback,
                             (wdparm_t)param) == 0);
      if (cnt % 2)
        {
          up_irq_restore(flags);
          sched_unlock();
        }

      /* Decide to wait for the callback or cancel the watchdog. */

      if (delay_ns % 2)
        {
          /* Wait for the callback. */

          while (cnt + 1 != param->callback_cnt)
            {
              wdtest_delay(delay_ns);
            }

          /* Check the delay if the callback count is odd. */

          if (cnt % 2)
            {
              diff = param->triggered_tick - wdset_tick;
              wdtest_checkdelay(diff, delay_tick);
            }
        }
      else
        {
          wd_cancel(wdog);
        }
    }
}

static void wdtest_callback_recursive(wdparm_t param)
{
  FAR wdtest_param_t *wdtest_param = (FAR wdtest_param_t *)param;
  clock_t             interval     = wdtest_param->interval;

  wdtest_param->callback_cnt   += 1;
  wdtest_param->triggered_tick  = clock_systime_ticks();

  wd_start(wdtest_param->wdog, interval,
           wdtest_callback_recursive, param);
}

static void wdtest_recursive(FAR struct wdog_s *wdog,
                             FAR wdtest_param_t *param,
                             clock_t delay_ns,
                             unsigned int times)
{
  uint64_t cnt;
  clock_t  wdset_tick;
  irqstate_t flags;

  wdtest_printf("wdtest_recursive %lldns\n", (long long)delay_ns);

  cnt = param->callback_cnt;

  param->wdog = wdog;
  param->interval = NSEC2TICK(delay_ns);

  wdtest_assert(param->interval >= 0);

  flags = up_irq_save();
  sched_lock();

  wdset_tick = clock_systime_ticks();

  wdtest_assert(wd_start(param->wdog, param->interval,
                         wdtest_callback_recursive,
                         (wdparm_t)param) == OK);

  up_irq_restore(flags);
  sched_unlock();

  wdtest_delay(times * delay_ns);

  wd_cancel(param->wdog);

  wdtest_printf("recursive wdog triggered %llu times, elapsed tick %lld\n",
                (unsigned long long)(param->callback_cnt - cnt),
                (long long)(param->triggered_tick - wdset_tick));
}

#ifdef CONFIG_SMP
/* The callback of the first start expects state 0, the one of the second
 * start state 1.  Each flips the state inside the critical section.
 */

static void wdtest_callback_crita(wdparm_t arg)
{
  FAR wdtest_param_t *param = (FAR wdtest_param_t *)arg;
  irqstate_t flags = enter_critical_section();

  wdtest_assert(param->state == 0);
  param->state = 1;
  leave_critical_section(flags);
}

static void wdtest_callback_critb(wdparm_t arg)
{
  FAR wdtest_param_t *param = (FAR wdtest_param_t *)arg;
  irqstate_t flags = enter_critical_section();

  wdtest_assert(param->state == 1);
  param->state = 0;
  leave_critical_section(flags);
}

/* Restart a wdog that may be expiring on another CPU.  Once wd_cancel() and
 * wd_start() have run in a critical section, the callback of the previous
 * start must not run any more, otherwise it sees the state of the next one.
 */

static void wdtest_critical_section(FAR struct wdog_s *wdog,
                                    FAR wdtest_param_t *param)
{
  irqstate_t flags;
  int cnt;

  for (cnt = 0; cnt < WDOGTEST_CRITSECT_ITER; cnt++)
    {
      flags = enter_critical_section();
      param->state = 0;
      wd_cancel(wdog);
      wd_start(wdog, 0, wdtest_callback_crita, (wdparm_t)param);
      leave_critical_section(flags);

      flags = enter_critical_section();
      param->state = 1;
      wd_cancel(wdog);
      wd_start(wdog, 0, wdtest_callback_critb, (wdparm_t)param);
      leave_critical_section(flags);

      wdtest_delay(NSEC_PER_TICK);
    }

  wd_cancel(wdog);
}
#endif

static void wdog_test_run(FAR wdtest_param_t *param)
{
  uint64_t             cnt;
  clock_t              rest;
  clock_t              delay;
  struct wdog_s        test_wdog;

  memset(&test_wdog, 0, sizeof(test_wdog));

  /* Wrong arguments of the wd_start */

  wdtest_assert(wd_start(NULL, 0, NULL, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(NULL, 0, wdtest_callback, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(NULL, -1, NULL, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(NULL, -1, wdtest_callback, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(&test_wdog, 0, NULL, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(&test_wdog, -1, NULL, (wdparm_t)NULL) != OK);
  wdtest_assert(wd_start(&test_wdog, -1, wdtest_callback, (wdparm_t)NULL)
                != OK);

  /* Wrong arguments of the wd_cancel */

  wdtest_assert(wd_cancel(NULL) != OK);
  wdtest_assert(wd_cancel(&test_wdog) != OK);

  /* Delay = 0 */

  wdtest_once(&test_wdog, param, 0);

  /* Delay > 0, small */

  wdtest_once(&test_wdog, param, 1);
  wdtest_once(&test_wdog, param, 10);
  wdtest_once(&test_wdog, param, 100);
  wdtest_once(&test_wdog, param, 1000);
  wdtest_once(&test_wdog, param, 10000);

  /* Delay > 0, middle 100us */

  wdtest_once(&test_wdog, param, 100000);
  wdtest_once(&test_wdog, param, 1000000);

#ifdef CONFIG_SMP
  /* Restart while the previous start may be expiring on another CPU */

  wdtest_critical_section(&test_wdog, param);
#endif

  /* Delay > 0, maximum */

  cnt = param->callback_cnt;

  /* Maximum */

  delay = WDOG_MAX_DELAY;
  wdtest_assert(wd_start(&test_wdog, delay,
                         wdtest_callback, (wdparm_t)param) == OK);

  /* Sleep for 1s */

  wdtest_delay(USEC_PER_SEC);

  /* Testing wd_gettime */

  wdtest_assert(wd_gettime(NULL) == 0);
  wdtest_assert(wd_cancel(NULL) != 0);

  /* Ensure watchdog not alarmed */

  wdtest_assert(cnt == param->callback_cnt);

  rest = wd_gettime(&test_wdog);

  wdtest_assert(rest < delay);

  wdtest_assert(wd_cancel(&test_wdog) == 0);

  wdtest_printf("wd_start with maximum delay, cancel OK, rest %lld\n",
                (long long)rest);

  /* Recursive wdog delay from 1000us to 10000us */

  wdtest_recursive(&test_wdog, param, 1000000, 100);
  wdtest_recursive(&test_wdog, param, 10000000, 10);

  /* Random delay ~12us */

  wdtest_rand(&test_wdog, param, 12345);

  /* Finally, cancel the wdog. */

  wd_cancel(&test_wdog);
}

/* Multi threaded */

static FAR void *wdog_test_thread(FAR void *param)
{
  wdog_test_run(param);
  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void wdog_test(void)
{
  unsigned int   thread_id;
  pthread_attr_t attr;
  pthread_t      pthreads[WDOGTEST_THREAD_NR];
  wdtest_param_t params[WDOGTEST_THREAD_NR];

  memset(params, 0, sizeof(params));

  printf("wdog_test start...\n");

  wdtest_assert(pthread_attr_init(&attr) == 0);

  /* Create wdog test thread */

  for (thread_id = 0; thread_id < WDOGTEST_THREAD_NR; thread_id++)
    {
      wdtest_assert(pthread_create(&pthreads[thread_id], &attr,
                                   wdog_test_thread, &params[thread_id])
                                   == 0);
    }

  for (thread_id = 0; thread_id < WDOGTEST_THREAD_NR; thread_id++)
    {
      pthread_join(pthreads[thread_id], NULL);
    }

  wdtest_assert(pthread_attr_destroy(&attr) == 0);

  printf("wdog_test end...\n");
}
#endif
