/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_poll_test.c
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
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <syslog.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include <sys/epoll.h>
#include <sys/select.h>
#include <errno.h>
#include <poll.h>
#include "fstest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define I_FILE1 "poll_test1"
#define I_FILE2 "poll_test2"
/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_poll01
 ****************************************************************************/

void test_nuttx_fs_poll01(FAR void **state)
{
  int poll01_fd1;
  int poll01_fd2;
  int poll01_ret;
  struct pollfd poll01_fds[5];

  poll01_fd1 = open(I_FILE1, O_RDONLY | O_CREAT, 0666);
  assert_true(poll01_fd1 >= 0);

  poll01_fds[0].fd = poll01_fd1;
  poll01_fds[0].events = POLLOUT;

  poll01_fd2 = open(I_FILE2, O_RDWR | O_CREAT, 0666);
  assert_true(poll01_fd2 >= 0);

  poll01_fds[1].fd = poll01_fd2;
  poll01_fds[1].events = POLLIN;

  poll01_ret = poll(poll01_fds, 2, 5);
  assert_int_equal(poll01_ret, 2);

  close(poll01_fd1);
  close(poll01_fd2);
}

/****************************************************************************
 * Name: test_nuttx_fs_poll02
 *
 * Description:
 *   poll() gives POLLNVAL for a descriptor that is not open, and it still
 *   reports the descriptor after it.
 *
 ****************************************************************************/

void test_nuttx_fs_poll02(FAR void **state)
{
  struct pollfd fds[2];
  int closedfd;
  int fd;
  int ret;

  /* Open the file first, so that the closed descriptor is another number */

  fd = open(I_FILE2, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
  assert_true(fd >= 0);

  closedfd = open(I_FILE1, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
  assert_true(closedfd >= 0);
  close(closedfd);

  fds[0].fd      = closedfd;
  fds[0].events  = POLLIN;
  fds[0].revents = -1;
  fds[1].fd      = fd;
  fds[1].events  = POLLIN;
  fds[1].revents = -1;

  ret = poll(fds, 2, 0);
  close(fd);

  assert_int_equal(ret, 2);
  assert_int_equal(fds[0].revents, POLLNVAL);
  assert_int_equal(fds[1].revents, POLLIN);
}

/****************************************************************************
 * Name: test_nuttx_fs_poll03
 *
 * Description:
 *   select() fails with EBADF for a descriptor that is not open.
 *
 ****************************************************************************/

void test_nuttx_fs_poll03(FAR void **state)
{
  struct timeval timeout;
  fd_set rfds;
  int closedfd;
  int ret;

  closedfd = open(I_FILE1, O_RDWR | O_CREAT | O_CLOEXEC, 0666);
  assert_true(closedfd >= 0);
  close(closedfd);

  FD_ZERO(&rfds);
  FD_SET(closedfd, &rfds);
  timeout.tv_sec  = 0;
  timeout.tv_usec = 0;

  errno = 0;
  ret = select(closedfd + 1, &rfds, NULL, NULL, &timeout);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EBADF);
}
