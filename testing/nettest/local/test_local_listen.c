/****************************************************************************
 * apps/testing/nettest/local/test_local_listen.c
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

/* listen() on a local stream socket that is connected */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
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
 * Private Functions
 ****************************************************************************/

/* listen() on fd fails with EINVAL.  Then a byte from fd still gets to
 * peer: the failed listen() did not change the connection.
 */

static void test_local_listen_einval(int fd, int peer)
{
  char c = 'x';

  assert_int_equal(listen(fd, 1), -1);
  assert_int_equal(errno, EINVAL);

  assert_int_equal(send(fd, &c, 1, 0), 1);
  c = 0;
  assert_int_equal(recv(peer, &c, 1, 0), 1);
  assert_int_equal(c, 'x');
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_listen_connected
 *
 * Description:
 *   listen() on a connected local stream socket fails with EINVAL (POSIX,
 *   Linux): an end of a socket pair, a connected client, an accepted
 *   socket, and a socket whose peer closed.
 *
 ****************************************************************************/

void test_local_listen_connected(FAR void **state)
{
  struct sockaddr_un addr;
  int listener;
  int client;
  int server;
  int sv[2];
  int ret;
  char c;

  /* The two ends of a socket pair */

  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0,
                                sv), errno);
  test_local_listen_einval(sv[0], sv[1]);
  test_local_listen_einval(sv[1], sv[0]);

  /* An end whose peer closed: recv() saw the end of the stream */

  close(sv[1]);
  assert_int_equal(recv(sv[0], &c, 1, 0), 0);
  assert_int_equal(listen(sv[0], 1), -1);
  assert_int_equal(errno, EINVAL);
  close(sv[0]);

  /* A client and the socket that accept() gave */

  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_LOCAL;
  snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/listen.%d",
           P_tmpdir, getpid());
  unlink(addr.sun_path);

  listener = socket(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_true(listener >= 0);
  assert_return_code(bind(listener, (FAR struct sockaddr *)&addr,
                          sizeof(addr)), errno);
  assert_return_code(listen(listener, 1), errno);

  client = socket(AF_LOCAL, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  assert_true(client >= 0);
  ret = connect(client, (FAR struct sockaddr *)&addr, sizeof(addr));
  assert_true(ret == 0 || errno == EINPROGRESS);
  server = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
  assert_true(server >= 0);

  test_local_listen_einval(client, server);
  test_local_listen_einval(server, client);

  /* A second listen() of the listener still works */

  assert_return_code(listen(listener, 2), errno);

  close(server);
  close(client);
  close(listener);
  unlink(addr.sun_path);
}
