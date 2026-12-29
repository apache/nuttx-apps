/****************************************************************************
 * apps/testing/drivers/drivertest/drivertest_pty.c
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

/* O_NONBLOCK of a pseudo terminal.  It belongs to one open file: read() and
 * write() of this file do not wait, and those of another open file of the
 * same device do.  An alarm ends a call that waits, so no case can hang.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PTY_TIMEOUT 1     /* Seconds before a call that waits ends */
#define PTY_MAXFILL 8192  /* More than a pseudo terminal can hold */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct pty_test_s
{
  int master;
  int slave;
  int other;     /* Another open file of the slave */
  char name[32]; /* The path of the slave */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void pty_alarm(int signo)
{
}

/* read() and write() that end with EINTR if they wait */

static ssize_t pty_read(int fd, FAR char *buf, size_t len)
{
  ssize_t ret;

  alarm(PTY_TIMEOUT);
  ret = read(fd, buf, len);
  alarm(0);
  return ret;
}

static ssize_t pty_write(int fd, FAR const char *buf, size_t len)
{
  ssize_t ret;

  alarm(PTY_TIMEOUT);
  ret = write(fd, buf, len);
  alarm(0);
  return ret;
}

static void pty_read_empty(int fd, int error)
{
  char c;

  assert_int_equal(pty_read(fd, &c, 1), -1);
  assert_int_equal(errno, error);
}

/* Write len bytes at a time until the terminal is full.  Return how many
 * bytes it took.
 */

static size_t pty_fill(int fd, FAR const char *buf, size_t len)
{
  size_t total = 0;
  ssize_t ret;

  while ((ret = pty_write(fd, buf, len)) > 0)
    {
      total += ret;
      assert_true(total < PTY_MAXFILL);
    }

  assert_int_equal(ret, -1);
  assert_int_equal(errno, EAGAIN);
  return total;
}

static int pty_setup(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;
  struct sigaction sa;

  /* No SA_RESTART: the signal ends the call */

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = pty_alarm;
  sigaction(SIGALRM, &sa, NULL);

  pty->slave  = -1;
  pty->other  = -1;
  pty->master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (pty->master < 0 || grantpt(pty->master) < 0 ||
      unlockpt(pty->master) < 0 ||
      ptsname_r(pty->master, pty->name, sizeof(pty->name)) != 0)
    {
      return -1;
    }

  return 0;
}

static int pty_teardown(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;

  if (pty->other >= 0)
    {
      close(pty->other);
    }

  if (pty->slave >= 0)
    {
      close(pty->slave);
    }

  if (pty->master >= 0)
    {
      close(pty->master);
    }

  return 0;
}

/****************************************************************************
 * Name: drivertest_pty_open
 *
 * Description:
 *   O_NONBLOCK of open(): read() without data and write() to a full
 *   terminal fail with EAGAIN.
 *
 ****************************************************************************/

static void drivertest_pty_open(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;
  char buf[16];

  pty->slave = open(pty->name, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  assert_true(pty->slave >= 0);

  pty_read_empty(pty->slave, EAGAIN);

  memset(buf, 'x', sizeof(buf));
  assert_true(pty_fill(pty->slave, buf, sizeof(buf)) > 0);
}

/****************************************************************************
 * Name: drivertest_pty_openpt
 *
 * Description:
 *   The same for the master.
 *
 ****************************************************************************/

static void drivertest_pty_openpt(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;
  char buf[16];

  close(pty->master);
  pty->master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  assert_true(pty->master >= 0);

  assert_return_code(unlockpt(pty->master), errno);
  assert_int_equal(ptsname_r(pty->master, pty->name, sizeof(pty->name)),
                   0);
  pty->slave = open(pty->name, O_RDWR | O_NOCTTY | O_CLOEXEC);
  assert_true(pty->slave >= 0);

  pty_read_empty(pty->master, EAGAIN);

  memset(buf, 'x', sizeof(buf));
  assert_true(pty_fill(pty->master, buf, sizeof(buf)) > 0);
}

/****************************************************************************
 * Name: drivertest_pty_fcntl
 *
 * Description:
 *   fcntl() changes O_NONBLOCK of its open file only, in both directions.
 *
 ****************************************************************************/

static void drivertest_pty_fcntl(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;

  pty->slave = open(pty->name, O_RDWR | O_NOCTTY | O_CLOEXEC);
  assert_true(pty->slave >= 0);
  pty->other = open(pty->name, O_RDWR | O_NOCTTY | O_CLOEXEC);
  assert_true(pty->other >= 0);

  assert_return_code(fcntl(pty->slave, F_SETFL, O_NONBLOCK), errno);
  pty_read_empty(pty->slave, EAGAIN);
  pty_read_empty(pty->other, EINTR);

  assert_return_code(fcntl(pty->other, F_SETFL, O_NONBLOCK), errno);
  assert_return_code(fcntl(pty->slave, F_SETFL, 0), errno);
  pty_read_empty(pty->slave, EINTR);
  pty_read_empty(pty->other, EAGAIN);
}

/****************************************************************************
 * Name: drivertest_pty_crnl
 *
 * Description:
 *   With ONLCR, a full terminal takes the CR and the NL of a new line, or
 *   none of them.  poll() does not report POLLOUT when write() fails with
 *   EAGAIN.
 *
 ****************************************************************************/

static void drivertest_pty_crnl(FAR void **state)
{
  FAR struct pty_test_s *pty = *state;
  struct pollfd pfd;
  char buf[2];
  size_t lines;
  size_t first;
  size_t i;

  /* A character before the new lines, or none: one of the two leaves space
   * for one byte.
   */

  for (first = 0; first < 2; first++)
    {
      pty->slave = open(pty->name,
                        O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
      assert_true(pty->slave >= 0);

      assert_int_equal(pty_write(pty->slave, "x", first), first);
      lines = pty_fill(pty->slave, "\n", 1);
      assert_true(lines > 0);

      pfd.fd      = pty->slave;
      pfd.events  = POLLOUT;
      pfd.revents = 0;
      assert_int_equal(poll(&pfd, 1, 0), 0);

      if (first > 0)
        {
          assert_int_equal(pty_read(pty->master, buf, 1), 1);
          assert_int_equal(buf[0], 'x');
        }

      for (i = 0; i < lines; i++)
        {
          assert_int_equal(pty_read(pty->master, buf, 1), 1);
          assert_int_equal(pty_read(pty->master, buf + 1, 1), 1);
          assert_memory_equal(buf, "\r\n", 2);
        }

      assert_int_equal(poll(&pfd, 1, 0), 1);
      assert_int_equal(pfd.revents, POLLOUT);
      close(pty->slave);
      pty->slave = -1;
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct pty_test_s pty;
  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test_prestate_setup_teardown(
      drivertest_pty_open, pty_setup, pty_teardown, &pty),
    cmocka_unit_test_prestate_setup_teardown(
      drivertest_pty_openpt, pty_setup, pty_teardown, &pty),
    cmocka_unit_test_prestate_setup_teardown(
      drivertest_pty_fcntl, pty_setup, pty_teardown, &pty),
    cmocka_unit_test_prestate_setup_teardown(
      drivertest_pty_crnl, pty_setup, pty_teardown, &pty),
  };

  return cmocka_run_group_tests(tests, NULL, NULL);
}
