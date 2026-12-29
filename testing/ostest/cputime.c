/****************************************************************************
 * apps/testing/ostest/cputime.c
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
#include <stdio.h>
#include <time.h>

#include <unistd.h>

#include "ostest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* CPU-time clock test parameters.  The tolerance covers the time the
 * test itself spends between clock_settime() and the read back, which is
 * a few hundred microseconds on a fast target and a few milliseconds on a
 * slow one.
 */

#define CPUTIME_SET_SEC       5
#define CPUTIME_SET_NSEC      500000000L
#define CPUTIME_TOLERANCE_SEC 1

#define CPUTIME_THREAD_SEC    2
#define CPUTIME_THREAD_NSEC   250000000L

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Set clock_id to sec/nsec and verify that a subsequent clock_gettime()
 * reads back a value that is at least the requested one and within the
 * tolerance.  The read-back may be slightly larger because the task
 * continues to accumulate CPU time between the two calls.
 */

static void cputime_set_and_check(clockid_t clock_id, long sec,
                                  long nsec)
{
  struct timespec set;
  struct timespec back;
  long delta;
  int ret;

  set.tv_sec  = sec;
  set.tv_nsec = nsec;

  ret = clock_settime(clock_id, &set);
  if (ret != OK)
    {
      printf("cputime_test: ERROR clock_settime(%ld, %ld) failed: %d\n",
             sec, nsec, errno);
      ASSERT(false);
      return;
    }

  back.tv_sec  = 0;
  back.tv_nsec = 0;

  ret = clock_gettime(clock_id, &back);
  if (ret != OK)
    {
      printf("cputime_test: ERROR clock_gettime failed: %d\n", errno);
      ASSERT(false);
      return;
    }

  delta = (long)(back.tv_sec - sec);
  if (delta < 0 || delta > CPUTIME_TOLERANCE_SEC)
    {
      printf("cputime_test: ERROR set %ld.%09ld got %ld.%09ld\n",
             sec, nsec, (long)back.tv_sec, (long)back.tv_nsec);
      ASSERT(false);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void cputime_test(void)
{
  struct timespec set;
  int ret;

  printf("cputime_test: Testing the CPU-time clocks\n");

  /* The process CPU clock must accept a set and read it back */

  cputime_set_and_check(CLOCK_PROCESS_CPUTIME_ID, CPUTIME_SET_SEC,
                        CPUTIME_SET_NSEC);

  /* The thread CPU clock behaves the same way */

  cputime_set_and_check(CLOCK_THREAD_CPUTIME_ID, CPUTIME_THREAD_SEC,
                        CPUTIME_THREAD_NSEC);

  /* A clock that is not settable must still be rejected */

  set.tv_sec  = 1;
  set.tv_nsec = 0;
  errno = 0;

  ret = clock_settime(CLOCK_MONOTONIC, &set);
  if (ret != ERROR || errno != EINVAL)
    {
      printf("cputime_test: ERROR CLOCK_MONOTONIC returned %d errno=%d, "
             "expected ERROR/EINVAL\n", ret, errno);
      ASSERT(false);
    }
}
