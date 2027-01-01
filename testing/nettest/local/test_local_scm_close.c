/****************************************************************************
 * apps/testing/nettest/local/test_local_scm_close.c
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

/* Send one byte, with the file fd if it is not negative */

static void local_scm_send(int sock, int fd)
{
  char cmsgbuf[CMSG_SPACE(sizeof(int))];
  FAR struct cmsghdr *cmsg;
  struct msghdr msg;
  struct iovec iov;
  char c = 'X';

  memset(&msg, 0, sizeof(msg));
  memset(cmsgbuf, 0, sizeof(cmsgbuf));

  iov.iov_base   = &c;
  iov.iov_len    = 1;
  msg.msg_iov    = &iov;
  msg.msg_iovlen = 1;

  if (fd >= 0)
    {
      msg.msg_control    = cmsgbuf;
      msg.msg_controllen = sizeof(cmsgbuf);

      cmsg = CMSG_FIRSTHDR(&msg);
      cmsg->cmsg_level = SOL_SOCKET;
      cmsg->cmsg_type  = SCM_RIGHTS;
      cmsg->cmsg_len   = CMSG_LEN(sizeof(int));
      memcpy(CMSG_DATA(cmsg), &fd, sizeof(int));
    }

  assert_int_equal(sendmsg(sock, &msg, 0), 1);
}

/* Receive one byte.  Return the file that came with it, or -1. */

static int local_scm_recv(int sock)
{
  char cmsgbuf[CMSG_SPACE(sizeof(int))];
  FAR struct cmsghdr *cmsg;
  struct msghdr msg;
  struct iovec iov;
  char c = 0;
  int fd = -1;

  memset(&msg, 0, sizeof(msg));
  memset(cmsgbuf, 0, sizeof(cmsgbuf));

  iov.iov_base       = &c;
  iov.iov_len        = 1;
  msg.msg_iov        = &iov;
  msg.msg_iovlen     = 1;
  msg.msg_control    = cmsgbuf;
  msg.msg_controllen = sizeof(cmsgbuf);

  assert_int_equal(recvmsg(sock, &msg, MSG_DONTWAIT), 1);
  assert_int_equal(c, 'X');

  cmsg = CMSG_FIRSTHDR(&msg);
  if (cmsg != NULL && cmsg->cmsg_level == SOL_SOCKET &&
      cmsg->cmsg_type == SCM_RIGHTS)
    {
      memcpy(&fd, CMSG_DATA(cmsg), sizeof(int));
    }

  return fd;
}

/* sv[0] sends the read end of a pipe and closes.  sv[1] must get it. */

static void local_scm_close(FAR int *sv)
{
  int p[2];
  char c;
  int fd;

  assert_return_code(pipe(p), errno);
  local_scm_send(sv[0], p[0]);
  close(sv[0]);
  close(p[0]);

  fd = local_scm_recv(sv[1]);
  close(sv[1]);
  assert_true(fd >= 0);

  assert_int_equal(write(p[1], "Y", 1), 1);
  assert_int_equal(read(fd, &c, 1), 1);
  assert_int_equal(c, 'Y');
  close(fd);
  close(p[1]);
}

/* Connect to the listener.  sv[0] is the client, and sv[1] the socket that
 * accept() gave.
 */

static void local_scm_connect(int listener,
                              FAR const struct sockaddr_un *addr,
                              socklen_t addrlen, FAR int *sv)
{
  int ret;

  sv[0] = socket(AF_LOCAL, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  assert_true(sv[0] >= 0);
  ret = connect(sv[0], (FAR const struct sockaddr *)addr, addrlen);
  assert_true(ret == 0 || errno == EINPROGRESS);
  sv[1] = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
  assert_true(sv[1] >= 0);
}

static int local_scm_listen(FAR const char *name,
                            FAR struct sockaddr_un *addr,
                            FAR socklen_t *addrlen)
{
  int listener;
  int len;

  /* An abstract name leaves no file */

  memset(addr, 0, sizeof(*addr));
  addr->sun_family = AF_LOCAL;
  len = snprintf(&addr->sun_path[1], sizeof(addr->sun_path) - 1, "%s.%d",
                 name, getpid());
  *addrlen = offsetof(struct sockaddr_un, sun_path) + 1 + len;

  listener = socket(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_true(listener >= 0);
  assert_return_code(bind(listener, (FAR struct sockaddr *)addr, *addrlen),
                     errno);
  assert_return_code(listen(listener, 2), errno);
  return listener;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_scm_close_pair
 *
 * Description:
 *   A file that comes over a socket pair is not lost if the sender closes
 *   its socket before recvmsg().
 *
 ****************************************************************************/

void test_local_scm_close_pair(FAR void **state)
{
  int sv[2];

  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0,
                                sv), errno);
  local_scm_close(sv);

#ifdef CONFIG_NET_LOCAL_DGRAM
  assert_return_code(socketpair(AF_LOCAL, SOCK_DGRAM | SOCK_CLOEXEC, 0,
                                sv), errno);
  local_scm_close(sv);
#endif
}

/****************************************************************************
 * Name: test_local_scm_close_accept
 *
 * Description:
 *   The same for a connection to a listener, in both directions.
 *
 ****************************************************************************/

void test_local_scm_close_accept(FAR void **state)
{
  struct sockaddr_un addr;
  socklen_t addrlen;
  int listener;
  int sv[2];
  int tmp;

  listener = local_scm_listen("scmaccept", &addr, &addrlen);

  local_scm_connect(listener, &addr, addrlen, sv);
  local_scm_close(sv);

  local_scm_connect(listener, &addr, addrlen, sv);
  tmp   = sv[0];
  sv[0] = sv[1];
  sv[1] = tmp;
  local_scm_close(sv);

  close(listener);
}

/****************************************************************************
 * Name: test_local_scm_close_other
 *
 * Description:
 *   A client whose peer has closed does not get the file that waits for
 *   another client.
 *
 ****************************************************************************/

void test_local_scm_close_other(FAR void **state)
{
  struct sockaddr_un addr;
  socklen_t addrlen;
  int listener;
  int sv1[2];
  int sv2[2];
  int p[2];
  int fd1;
  int fd2;

  listener = local_scm_listen("scmother", &addr, &addrlen);
  local_scm_connect(listener, &addr, addrlen, sv1);
  local_scm_connect(listener, &addr, addrlen, sv2);
  close(listener);

  assert_return_code(pipe(p), errno);
  local_scm_send(sv2[1], p[0]);
  local_scm_send(sv1[1], -1);
  close(sv1[1]);
  close(p[0]);
  close(p[1]);

  fd1 = local_scm_recv(sv1[0]);
  fd2 = local_scm_recv(sv2[0]);
  close(sv1[0]);
  close(sv2[0]);
  close(sv2[1]);

  assert_int_equal(fd1, -1);
  assert_true(fd2 >= 0);
  close(fd2);
}
