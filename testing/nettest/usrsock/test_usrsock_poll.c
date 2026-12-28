/****************************************************************************
 * apps/testing/nettest/usrsock/test_usrsock_poll.c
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

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cmocka.h>

#include "test_usrsock.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_usrsock_new_socket
 *
 * Description:
 *   Create a socket, and wait until the daemon has reported the events of
 *   all its sockets once.
 *
 *   The data of the connection is sent after the new socket exists.  The
 *   daemon looks at all its sockets at the same time.  So when the data can
 *   be received, the daemon has also reported what it says about the new
 *   socket.
 *
 ****************************************************************************/

static int test_usrsock_new_socket(FAR struct test_usrsock_state_s *st)
{
  char buf;

  st->fd = socket(AF_INET, SOCK_STREAM, 0);
  assert_return_code(st->fd, errno);

  assert_int_equal(send(st->client, "x", 1, 0), 1);
  assert_int_equal(recv(st->peer, &buf, 1, 0), 1);
  return st->fd;
}

/****************************************************************************
 * Name: test_usrsock_pollin
 *
 * Description:
 *   Return the result of poll() for POLLIN, and the events in revents.
 *
 ****************************************************************************/

static int test_usrsock_pollin(int fd, int timeout, FAR short *revents)
{
  struct pollfd pfd;
  int ret;

  memset(&pfd, 0, sizeof(pfd));
  pfd.fd     = fd;
  pfd.events = POLLIN;
  ret        = poll(&pfd, 1, timeout);
  *revents   = pfd.revents;
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_usrsock_poll_listen
 *
 * Description:
 *   A program creates a socket and calls listen() later.  poll() must not
 *   report a client before there is one, and accept() fails with EAGAIN.
 *
 ****************************************************************************/

void test_usrsock_poll_listen(FAR void **state)
{
  FAR struct test_usrsock_state_s *st = *state;
  struct sockaddr_in addr;
  short revents;
  int ret;
  int fd;

  /* Make room for the connection of this test: the number of sockets is
   * limited (NET_USRSOCK_PREALLOC_CONNS).
   */

  fd = test_usrsock_new_socket(st);
  close(st->peer);
  close(st->client);
  st->peer   = -1;
  st->client = -1;

  test_usrsock_listen(fd, &addr);

  ret = test_usrsock_pollin(fd, 0, &revents);
  assert_int_equal(revents, 0);
  assert_int_equal(ret, 0);

  assert_return_code(fcntl(fd, F_SETFL, O_NONBLOCK), errno);
  assert_int_equal(accept(fd, NULL, NULL), -1);
  assert_int_equal(errno, EAGAIN);

  /* With a client, both work */

  st->client = socket(AF_INET, SOCK_STREAM, 0);
  assert_return_code(st->client, errno);
  assert_return_code(connect(st->client, (FAR struct sockaddr *)&addr,
                             sizeof(addr)), errno);

  ret = test_usrsock_pollin(fd, TEST_USRSOCK_TIMEOUT, &revents);
  assert_int_equal(revents, POLLIN);
  assert_int_equal(ret, 1);

  st->peer = accept(fd, NULL, NULL);
  assert_return_code(st->peer, errno);
}

/****************************************************************************
 * Name: test_usrsock_poll_connect
 *
 * Description:
 *   A program creates a socket and calls connect() later.  poll() must not
 *   report data before the other side has sent any.
 *
 ****************************************************************************/

void test_usrsock_poll_connect(FAR void **state)
{
  FAR struct test_usrsock_state_s *st = *state;
  short revents;
  char buf;
  int ret;
  int fd;

  fd = test_usrsock_new_socket(st);

  assert_return_code(connect(fd, (FAR struct sockaddr *)&st->addr,
                             sizeof(st->addr)), errno);

  ret = test_usrsock_pollin(fd, 0, &revents);
  assert_int_equal(revents, 0);
  assert_int_equal(ret, 0);

  /* With data, it does */

  close(st->peer);
  st->peer = accept(st->listener, NULL, NULL);
  assert_return_code(st->peer, errno);
  assert_int_equal(send(st->peer, "y", 1, 0), 1);

  ret = test_usrsock_pollin(fd, TEST_USRSOCK_TIMEOUT, &revents);
  assert_int_equal(revents, POLLIN);
  assert_int_equal(ret, 1);
  assert_int_equal(recv(fd, &buf, 1, 0), 1);
  assert_int_equal(buf, 'y');
}

/****************************************************************************
 * Name: test_usrsock_poll_twice
 *
 * Description:
 *   Two waiters for the same socket, as when two threads call poll().  To
 *   have both at the same time, one poll() has the socket twice.  The second
 *   one must not report an error, and both must see the event.
 *
 ****************************************************************************/

void test_usrsock_poll_twice(FAR void **state)
{
  FAR struct test_usrsock_state_s *st = *state;
  struct pollfd pfd[2];
  int ret;

  memset(pfd, 0, sizeof(pfd));
  pfd[0].fd     = st->peer;
  pfd[0].events = POLLIN;
  pfd[1].fd     = st->peer;
  pfd[1].events = POLLIN;

  ret = poll(pfd, 2, 0);
  assert_int_equal(pfd[0].revents, 0);
  assert_int_equal(pfd[1].revents, 0);
  assert_int_equal(ret, 0);

  assert_int_equal(send(st->client, "z", 1, 0), 1);

  ret = poll(pfd, 2, TEST_USRSOCK_TIMEOUT);
  assert_int_equal(pfd[0].revents, POLLIN);
  assert_int_equal(pfd[1].revents, POLLIN);
  assert_int_equal(ret, 2);
}
