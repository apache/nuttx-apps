/****************************************************************************
 * apps/testing/nettest/local/test_local_recv.c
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

/* What recv() of a local stream socket returns if there is no data: EAGAIN
 * if the peer can still send, and 0 if it cannot.  No case here can wait.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cmocka.h>

#include "test_local.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* The connection of a case.  The teardown closes what is still open. */

struct test_local_recv_s
{
  struct sockaddr_un addr;
  int listener;
  int fd[2];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct test_local_recv_s g_recv;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void test_local_recv_close(FAR int *fd)
{
  if (*fd >= 0)
    {
      close(*fd);
      *fd = -1;
    }
}

static void test_local_recv_pair(void)
{
  test_local_recv_close(&g_recv.fd[0]);
  test_local_recv_close(&g_recv.fd[1]);
  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0,
                                g_recv.fd), errno);
}

/* fd[0] is the client, and fd[1] is the socket that accept() gave */

static void test_local_recv_connect(void)
{
  int ret;

  test_local_recv_close(&g_recv.fd[0]);
  test_local_recv_close(&g_recv.fd[1]);

  if (g_recv.listener < 0)
    {
      memset(&g_recv.addr, 0, sizeof(g_recv.addr));
      g_recv.addr.sun_family = AF_LOCAL;
      snprintf(g_recv.addr.sun_path, sizeof(g_recv.addr.sun_path),
               "%s/recv.%d", P_tmpdir, getpid());
      unlink(g_recv.addr.sun_path);

      g_recv.listener = socket(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
      assert_true(g_recv.listener >= 0);
      assert_return_code(bind(g_recv.listener,
                              (FAR struct sockaddr *)&g_recv.addr,
                              sizeof(g_recv.addr)), errno);
      assert_return_code(listen(g_recv.listener, 1), errno);
    }

  g_recv.fd[0] = socket(AF_LOCAL,
                        SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  assert_true(g_recv.fd[0] >= 0);
  ret = connect(g_recv.fd[0], (FAR struct sockaddr *)&g_recv.addr,
                sizeof(g_recv.addr));
  assert_true(ret == 0 || errno == EINPROGRESS);
  g_recv.fd[1] = accept4(g_recv.listener, NULL, NULL, SOCK_CLOEXEC);
  assert_true(g_recv.fd[1] >= 0);

  /* Only the flags of recv() decide if it waits */

  assert_return_code(fcntl(g_recv.fd[0], F_SETFL, 0), errno);
}

static void test_local_recv_empty(int fd, int flags)
{
  char buf[16];

  assert_int_equal(recv(fd, buf, sizeof(buf), flags), -1);
  assert_true(errno == EAGAIN || errno == EWOULDBLOCK);
}

/* The other end sends 4 bytes and then nothing more.  half: it does this
 * with shutdown(), and stays open.
 */

static void test_local_recv_end(int end, int flags, bool half)
{
  FAR int *peer = &g_recv.fd[1 - end];
  int fd = g_recv.fd[end];
  char buf[16];

  test_local_recv_empty(fd, flags);
  assert_int_equal(send(*peer, "text", 4, 0), 4);

  if (half)
    {
      assert_return_code(shutdown(*peer, SHUT_WR), errno);
    }
  else
    {
      test_local_recv_close(peer);
    }

  /* First the data, then the end, and it stays the end */

  assert_int_equal(recv(fd, buf, sizeof(buf), flags), 4);
  assert_memory_equal(buf, "text", 4);
  assert_int_equal(recv(fd, buf, sizeof(buf), flags), 0);
  assert_int_equal(recv(fd, buf, sizeof(buf), flags), 0);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_recv_setup, test_local_recv_teardown
 *
 * Description:
 *   Close what a case left open, also if it failed.
 *
 ****************************************************************************/

int test_local_recv_setup(FAR void **state)
{
  g_recv.listener = -1;
  g_recv.fd[0]    = -1;
  g_recv.fd[1]    = -1;
  return 0;
}

int test_local_recv_teardown(FAR void **state)
{
  test_local_recv_close(&g_recv.fd[0]);
  test_local_recv_close(&g_recv.fd[1]);

  if (g_recv.listener >= 0)
    {
      test_local_recv_close(&g_recv.listener);
      unlink(g_recv.addr.sun_path);
    }

  return 0;
}

/****************************************************************************
 * Name: test_local_recv_dontwait_close
 *
 * Description:
 *   recv(MSG_DONTWAIT) returns 0 after the peer closed, for both ends of a
 *   socket pair.
 *
 ****************************************************************************/

void test_local_recv_dontwait_close(FAR void **state)
{
  int end;

  for (end = 0; end < 2; end++)
    {
      test_local_recv_pair();
      test_local_recv_end(end, MSG_DONTWAIT, false);
    }
}

/****************************************************************************
 * Name: test_local_recv_dontwait_shutdown
 *
 * Description:
 *   The same if the peer called shutdown(SHUT_WR).  The other direction
 *   still works.
 *
 ****************************************************************************/

void test_local_recv_dontwait_shutdown(FAR void **state)
{
  int end;
  char c;

  for (end = 0; end < 2; end++)
    {
      test_local_recv_pair();
      test_local_recv_end(end, MSG_DONTWAIT, true);

      assert_int_equal(send(g_recv.fd[end], "x", 1, 0), 1);
      assert_int_equal(recv(g_recv.fd[1 - end], &c, 1, MSG_DONTWAIT), 1);
      assert_int_equal(c, 'x');
      test_local_recv_empty(g_recv.fd[1 - end], MSG_DONTWAIT);
    }
}

/****************************************************************************
 * Name: test_local_recv_dontwait_accept
 *
 * Description:
 *   The same for a client and for the socket that accept() gave.
 *
 ****************************************************************************/

void test_local_recv_dontwait_accept(FAR void **state)
{
  int end;

  for (end = 0; end < 2; end++)
    {
      test_local_recv_connect();
      test_local_recv_end(end, MSG_DONTWAIT, false);
      test_local_recv_connect();
      test_local_recv_end(end, MSG_DONTWAIT, true);
    }
}

/****************************************************************************
 * Name: test_local_recv_nonblock_close
 *
 * Description:
 *   The same with O_NONBLOCK instead of MSG_DONTWAIT.
 *
 ****************************************************************************/

void test_local_recv_nonblock_close(FAR void **state)
{
  int end;

  for (end = 0; end < 2; end++)
    {
      test_local_recv_pair();
      assert_return_code(fcntl(g_recv.fd[end], F_SETFL, O_NONBLOCK), errno);
      test_local_recv_end(end, 0, false);
    }
}

/****************************************************************************
 * Name: test_local_recv_dontwait_peek
 *
 * Description:
 *   MSG_PEEK with MSG_DONTWAIT: EAGAIN, the data that stays, and 0 at the
 *   end.
 *
 ****************************************************************************/

void test_local_recv_dontwait_peek(FAR void **state)
{
  char buf[16];

  test_local_recv_pair();
  test_local_recv_empty(g_recv.fd[0], MSG_DONTWAIT | MSG_PEEK);
  assert_int_equal(send(g_recv.fd[1], "text", 4, 0), 4);
  test_local_recv_close(&g_recv.fd[1]);

  assert_int_equal(recv(g_recv.fd[0], buf, 4, MSG_DONTWAIT | MSG_PEEK), 4);
  assert_memory_equal(buf, "text", 4);
  memset(buf, 0, sizeof(buf));
  assert_int_equal(recv(g_recv.fd[0], buf, 4, MSG_DONTWAIT), 4);
  assert_memory_equal(buf, "text", 4);
  assert_int_equal(recv(g_recv.fd[0], buf, 4, MSG_DONTWAIT | MSG_PEEK), 0);
  assert_int_equal(recv(g_recv.fd[0], buf, 4, MSG_DONTWAIT), 0);
}

/****************************************************************************
 * Name: test_local_recv_dontwait_iov
 *
 * Description:
 *   recvmsg(MSG_DONTWAIT) with several buffers.
 *
 ****************************************************************************/

void test_local_recv_dontwait_iov(FAR void **state)
{
  struct msghdr msg;
  struct iovec iov[3];
  char buf[6];
  int i;

  memset(&msg, 0, sizeof(msg));
  msg.msg_iov    = iov;
  msg.msg_iovlen = 3;

  for (i = 0; i < 3; i++)
    {
      iov[i].iov_base = &buf[i * 2];
      iov[i].iov_len  = 2;
    }

  test_local_recv_pair();
  assert_int_equal(recvmsg(g_recv.fd[0], &msg, MSG_DONTWAIT), -1);
  assert_true(errno == EAGAIN || errno == EWOULDBLOCK);
  assert_int_equal(send(g_recv.fd[1], "text", 4, 0), 4);
  test_local_recv_close(&g_recv.fd[1]);

  /* The end comes in the third buffer, but the data is there */

  assert_int_equal(recvmsg(g_recv.fd[0], &msg, MSG_DONTWAIT), 4);
  assert_memory_equal(buf, "text", 4);
  assert_int_equal(recvmsg(g_recv.fd[0], &msg, MSG_DONTWAIT), 0);
}

/****************************************************************************
 * Name: test_local_recv_peek_length
 *
 * Description:
 *   recv(MSG_PEEK) returns how many bytes there are, and not the size of
 *   the buffer.
 *
 ****************************************************************************/

void test_local_recv_peek_length(FAR void **state)
{
  char buf[16];

  test_local_recv_pair();
  assert_int_equal(send(g_recv.fd[1], "text", 4, 0), 4);
  assert_int_equal(recv(g_recv.fd[0], buf, sizeof(buf), MSG_PEEK), 4);
  assert_memory_equal(buf, "text", 4);
  assert_int_equal(recv(g_recv.fd[0], buf, sizeof(buf), 0), 4);
  assert_memory_equal(buf, "text", 4);
}

/****************************************************************************
 * Name: test_local_recv_nonblock_peek
 *
 * Description:
 *   MSG_PEEK with O_NONBLOCK: EAGAIN if there is no data, and 0 at the
 *   end.
 *
 ****************************************************************************/

void test_local_recv_nonblock_peek(FAR void **state)
{
  char buf[16];

  test_local_recv_pair();
  assert_return_code(fcntl(g_recv.fd[0], F_SETFL, O_NONBLOCK), errno);
  test_local_recv_empty(g_recv.fd[0], MSG_PEEK);
  test_local_recv_close(&g_recv.fd[1]);
  assert_int_equal(recv(g_recv.fd[0], buf, sizeof(buf), MSG_PEEK), 0);
}
