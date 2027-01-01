/****************************************************************************
 * apps/testing/drivers/drivertest/drivertest_oneshot_cancel.c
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
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>
#include <nuttx/timers/oneshot.h>
#include <nuttx/timers/oneshot_test.h>

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cmocka.h>

/****************************************************************************
 * Private Data
 ****************************************************************************/

static void oneshot_cancel_test_cancel(
  FAR struct oneshot_lowerhalf_s *lower);
static int oneshot_cancel_test_cancel_remaining(
  FAR struct oneshot_lowerhalf_s *lower, FAR clkcnt_t *remaining);

static unsigned int g_cancel_calls;
static unsigned int g_cancel_remaining_calls;
static clkcnt_t g_cancel_remaining_count;
static int g_cancel_remaining_error;

static const struct oneshot_operations_s g_cancel_ops =
{
  .cancel = oneshot_cancel_test_cancel,
};

static const struct oneshot_operations_s g_cancel_remaining_ops =
{
  .cancel = oneshot_cancel_test_cancel,
  .cancel_remaining = oneshot_cancel_test_cancel_remaining,
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void oneshot_cancel_test_cancel(
  FAR struct oneshot_lowerhalf_s *lower)
{
  UNUSED(lower);
  g_cancel_calls++;
}

static int oneshot_cancel_test_cancel_remaining(
  FAR struct oneshot_lowerhalf_s *lower, FAR clkcnt_t *remaining)
{
  UNUSED(lower);
  g_cancel_remaining_calls++;

  if (g_cancel_remaining_error < 0)
    {
      return g_cancel_remaining_error;
    }

  *remaining = g_cancel_remaining_count;
  return OK;
}

static void oneshot_cancel_test_set_count(int fd, clkcnt_t count)
{
  assert_int_equal(ioctl(fd, ONESHOT_MOCKIOC_SET_COUNT,
                         (unsigned long)(uintptr_t)&count), OK);
}

static void oneshot_cancel_test_start(int fd, time_t seconds)
{
  struct oneshot_start_s start =
  {
    0
  };

  start.event.sigev_notify = SIGEV_NONE;
  start.ts.tv_sec = seconds;
  start.ts.tv_nsec = 0;

  assert_int_equal(ioctl(fd, OSIOC_START,
                         (unsigned long)(uintptr_t)&start), OK);
}

static void oneshot_cancel_test_expect_remaining(
  int fd, time_t seconds, long nanoseconds)
{
  struct timespec remaining =
  {
    0
  };

  assert_int_equal(ioctl(fd, OSIOC_CANCEL,
                         (unsigned long)(uintptr_t)&remaining), OK);
  assert_int_equal(remaining.tv_sec, seconds);
  assert_int_equal(remaining.tv_nsec, nanoseconds);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

static void drivertest_oneshot_cancel(FAR void **state)
{
  struct timespec remaining =
  {
    0
  };

  struct oneshot_lowerhalf_s lower =
  {
    .ops = &g_cancel_ops
  };

  struct oneshot_lowerhalf_s lower_remaining =
  {
    .ops = &g_cancel_remaining_ops
  };

  int control_fd;
  int oneshot_fd;

  UNUSED(state);

  printf("oneshot_cancel_test: start\n");

  control_fd = open(ONESHOT_MOCK_CONTROL_PATH, O_RDWR);
  assert_true(control_fd >= 0);

  oneshot_fd = open(ONESHOT_MOCK_DEVICE_PATH, O_RDWR);
  assert_true(oneshot_fd >= 0);

  oneshot_cancel_test_expect_remaining(oneshot_fd, 0, 0);

  oneshot_cancel_test_set_count(control_fd, 5000);
  oneshot_cancel_test_start(oneshot_fd, 10);
  oneshot_cancel_test_set_count(control_fd, 7000);
  oneshot_cancel_test_expect_remaining(oneshot_fd, 8, 0);
  oneshot_cancel_test_expect_remaining(oneshot_fd, 0, 0);

  oneshot_cancel_test_set_count(control_fd, 10000);
  oneshot_cancel_test_start(oneshot_fd, 1);
  oneshot_cancel_test_set_count(control_fd, 11000);
  oneshot_cancel_test_expect_remaining(oneshot_fd, 0, 0);

  close(oneshot_fd);
  close(control_fd);

  oneshot_count_init(&lower, 1000);

  g_cancel_calls = 0;
  assert_int_equal(oneshot_cancel(&lower, NULL), OK);
  assert_int_equal(g_cancel_calls, 1);

  remaining.tv_sec = 7;
  remaining.tv_nsec = 123;
  assert_int_equal(oneshot_cancel(&lower, &remaining), -ENOTSUP);
  assert_int_equal(g_cancel_calls, 2);
  assert_int_equal(remaining.tv_sec, 7);
  assert_int_equal(remaining.tv_nsec, 123);

  oneshot_count_init(&lower_remaining, 1000);
  g_cancel_remaining_calls = 0;
  g_cancel_remaining_count = 1125;
  g_cancel_remaining_error = OK;

  assert_int_equal(oneshot_cancel(&lower_remaining, NULL), OK);
  assert_int_equal(g_cancel_remaining_calls, 1);

  assert_int_equal(oneshot_cancel(&lower_remaining, &remaining), OK);
  assert_int_equal(g_cancel_remaining_calls, 2);
  assert_int_equal(remaining.tv_sec, 1);
  assert_int_equal(remaining.tv_nsec, 125000000);

  g_cancel_remaining_error = -EIO;
  assert_int_equal(oneshot_cancel(&lower_remaining, &remaining), -EIO);
  assert_int_equal(g_cancel_remaining_calls, 3);
  assert_int_equal(remaining.tv_sec, 1);
  assert_int_equal(remaining.tv_nsec, 125000000);

  printf("oneshot_cancel_test: complete\n");
}

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test(drivertest_oneshot_cancel)
  };

  UNUSED(argc);
  UNUSED(argv);

  return cmocka_run_group_tests(tests, NULL, NULL);
}
