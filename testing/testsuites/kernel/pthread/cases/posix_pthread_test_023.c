/****************************************************************************
 * apps/testing/testsuites/kernel/pthread/cases/posix_pthread_test_023.c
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

#include <string.h>

#include "PthreadTest.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *test_nuttx_pthread_prio_thread(FAR void *arg)
{
  return NULL;
}

/****************************************************************************
 * Name: test_nuttx_pthread_prio_create
 *
 * Description:
 *   Create a thread with explicit attributes of the policy and the
 *   priority.  Return the result of pthread_attr_setschedparam() when it
 *   fails, otherwise the result of pthread_create().  A thread that starts
 *   at a priority out of the range gets a normal priority, so that the
 *   join ends.
 *
 ****************************************************************************/

static int test_nuttx_pthread_prio_create(int policy, int priority)
{
  struct sched_param param;
  pthread_attr_t attr;
  pthread_t thread;
  int ret;

  memset(&param, 0, sizeof(param));
  param.sched_priority = priority;

  assert_int_equal(pthread_attr_init(&attr), 0);
  assert_int_equal(pthread_attr_setinheritsched(&attr,
                                                PTHREAD_EXPLICIT_SCHED), 0);
  assert_int_equal(pthread_attr_setschedpolicy(&attr, policy), 0);

  ret = pthread_attr_setschedparam(&attr, &param);
  if (ret != 0)
    {
      pthread_attr_destroy(&attr);
      return ret;
    }

  ret = pthread_create(&thread, &attr, test_nuttx_pthread_prio_thread,
                       NULL);
  if (ret == 0)
    {
      if (priority < sched_get_priority_min(policy))
        {
          pthread_setschedprio(thread, PTHREAD_PRIORITY_TEST);
        }

      pthread_join(thread, NULL);
    }

  pthread_attr_destroy(&attr);
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_pthread_test23
 *
 * Description:
 *   pthread_attr_setschedparam() refuses a priority that pthread_attr_t
 *   cannot hold, and pthread_create() refuses a priority that the policy
 *   does not take.  The lowest priority of the policy is taken.
 *
 ****************************************************************************/

void test_nuttx_pthread_test23(FAR void **state)
{
  struct sched_param param;
  pthread_attr_t attr;

  memset(&param, 0, sizeof(param));
  assert_int_equal(pthread_attr_init(&attr), 0);

  param.sched_priority = -1;
  assert_int_equal(pthread_attr_setschedparam(&attr, &param), EINVAL);

  param.sched_priority = sched_get_priority_max(SCHED_FIFO) + 1;
  assert_int_equal(pthread_attr_setschedparam(&attr, &param), EINVAL);

#ifdef CONFIG_SCHED_SPORADIC
  /* The low priority counts only for SCHED_SPORADIC */

  param.sched_priority = PTHREAD_PRIORITY_TEST;
  param.sched_ss_low_priority = -1;
  assert_int_equal(pthread_attr_setschedpolicy(&attr, SCHED_FIFO), 0);
  assert_int_equal(pthread_attr_setschedparam(&attr, &param), 0);
  assert_int_equal(pthread_attr_setschedpolicy(&attr, SCHED_SPORADIC), 0);
  assert_int_equal(pthread_attr_setschedparam(&attr, &param), EINVAL);
#endif

  pthread_attr_destroy(&attr);

  assert_int_equal(test_nuttx_pthread_prio_create(SCHED_FIFO, 0), EINVAL);
  assert_int_equal(test_nuttx_pthread_prio_create(SCHED_RR, 0), EINVAL);
  assert_int_equal(test_nuttx_pthread_prio_create(SCHED_FIFO,
                     sched_get_priority_min(SCHED_FIFO)), 0);
}
