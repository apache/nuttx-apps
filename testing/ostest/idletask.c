/****************************************************************************
 * apps/testing/ostest/idletask.c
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
#include <sched.h>
#include <stdio.h>

#include "ostest.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: idletask_test
 *
 * Description:
 *   The IDLE task of CPU n has the task ID n.  sched_setscheduler() and
 *   sched_setparam() must not change the IDLE tasks of CPU 1 and up.
 *
 ****************************************************************************/

void idletask_test(void)
{
  struct sched_param before;
  struct sched_param after;
  struct sched_param param;
  int policy;
  pid_t pid;
  int ret;

  printf("idletask_test: Starting test\n");

  for (pid = 1; pid < CONFIG_NCPUS; pid++)
    {
      policy = sched_getscheduler(pid);
      ret = sched_getparam(pid, &before);
      if (policy < 0 || ret < 0)
        {
          printf("idletask_test: ERROR: no task %d, errno=%d\n",
                 pid, errno);
          ASSERT(false);
          continue;
        }

      param.sched_priority = sched_get_priority_max(SCHED_FIFO);
      ret = sched_setscheduler(pid, SCHED_FIFO, &param);
      if (ret != ERROR || errno != EPERM)
        {
          printf("idletask_test: ERROR: sched_setscheduler(%d) "
                 "returned %d, errno=%d\n", pid, ret, errno);
          ASSERT(false);
        }

      ret = sched_setparam(pid, &param);
      if (ret != ERROR || errno != EPERM)
        {
          printf("idletask_test: ERROR: sched_setparam(%d) "
                 "returned %d, errno=%d\n", pid, ret, errno);
          ASSERT(false);
        }

      if (sched_getscheduler(pid) != policy ||
          sched_getparam(pid, &after) < 0 ||
          after.sched_priority != before.sched_priority)
        {
          printf("idletask_test: ERROR: task %d changed\n", pid);
          ASSERT(false);
        }
    }

  printf("idletask_test: PASSED\n");
}
