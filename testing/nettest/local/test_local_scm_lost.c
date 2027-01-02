/****************************************************************************
 * apps/testing/nettest/local/test_local_scm_lost.c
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

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cmocka.h>

#include "test_local.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_SCM_MAX  4   /* No socket has more files than this */
#define TEST_SCM_NEST 32  /* Sockets that wait in each other */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct scm_sender_s
{
  int sd;      /* The socket to send on */
  int file;    /* The file to send */
  int ret;     /* The result of sendmsg() */
  int errcode; /* Its errno */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: scm_trysend and scm_send
 *
 * Description:
 *   Send one byte with the first 'count' files of the array.
 *
 ****************************************************************************/

static ssize_t scm_trysend(int sd, FAR const int *files, int count)
{
  union
  {
    struct cmsghdr align;
    char buf[CMSG_SPACE(sizeof(int) * TEST_SCM_MAX)];
  } control;

  FAR struct cmsghdr *cmsg;
  struct msghdr msg;
  struct iovec iov;
  char byte = 'x';

  memset(&msg, 0, sizeof(msg));
  memset(&control, 0, sizeof(control));
  iov.iov_base       = &byte;
  iov.iov_len        = 1;
  msg.msg_iov        = &iov;
  msg.msg_iovlen     = 1;
  msg.msg_control    = &control;
  msg.msg_controllen = CMSG_SPACE(sizeof(int) * count);
  cmsg               = CMSG_FIRSTHDR(&msg);
  cmsg->cmsg_level   = SOL_SOCKET;
  cmsg->cmsg_type    = SCM_RIGHTS;
  cmsg->cmsg_len     = CMSG_LEN(sizeof(int) * count);
  memcpy(CMSG_DATA(cmsg), files, sizeof(int) * count);
  return sendmsg(sd, &msg, MSG_NOSIGNAL);
}

static void scm_send(int sd, FAR const int *files, int count)
{
  assert_int_equal(scm_trysend(sd, files, count), 1);
}

static FAR void *scm_sender(FAR void *arg)
{
  FAR struct scm_sender_s *sender = arg;

  sender->ret     = scm_trysend(sender->sd, &sender->file, 1);
  sender->errcode = errno;
  return NULL;
}

/****************************************************************************
 * Name: scm_receive
 *
 * Description:
 *   Receive one byte, with space for 'space' files, and close the files.
 *   Return their number, or -1 on an error or if one of them was not open.
 *   'lost' tells if the call set MSG_CTRUNC.  This function does not assert,
 *   because a caller first has to restore the limit of the descriptors.
 *
 ****************************************************************************/

static int scm_receive(int sd, int space, int flags, FAR bool *lost)
{
  union
  {
    struct cmsghdr align;
    char buf[CMSG_SPACE(sizeof(int) * TEST_SCM_MAX)];
  } control;

  int files[TEST_SCM_MAX];
  FAR struct cmsghdr *cmsg;
  struct msghdr msg;
  struct iovec iov;
  bool valid = true;
  char byte;
  int count;
  int i;

  memset(&msg, 0, sizeof(msg));
  iov.iov_base       = &byte;
  iov.iov_len        = 1;
  msg.msg_iov        = &iov;
  msg.msg_iovlen     = 1;
  msg.msg_control    = &control;
  msg.msg_controllen = CMSG_SPACE(sizeof(int) * space);

  /* recvmsg() must not keep a flag that is already there */

  msg.msg_flags      = MSG_CTRUNC;

  if (recvmsg(sd, &msg, flags | MSG_DONTWAIT) != 1)
    {
      return -1;
    }

  *lost = (msg.msg_flags & MSG_CTRUNC) != 0;

  cmsg = CMSG_FIRSTHDR(&msg);
  if (cmsg == NULL)
    {
      return 0;
    }

  count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
  if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
      count < 1 || count > TEST_SCM_MAX)
    {
      return -1;
    }

  memcpy(files, CMSG_DATA(cmsg), sizeof(int) * count);
  for (i = 0; i < count; i++)
    {
      if (close(files[i]) < 0)
        {
          valid = false;
        }
    }

  return valid ? count : -1;
}

/****************************************************************************
 * Name: scm_pair and scm_closed
 *
 * Description:
 *   Make a socket pair, and tell if the other end of a pair is closed.
 *
 ****************************************************************************/

static void scm_pair(FAR int *sv)
{
  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0,
                                sv), errno);
}

static bool scm_closed(int sd)
{
  char byte;

  return recv(sd, &byte, 1, MSG_DONTWAIT) == 0;
}

/****************************************************************************
 * Name: scm_open
 *
 * Description:
 *   Make a socket pair, and open the files to send.
 *
 ****************************************************************************/

static void scm_open(FAR int *sv, FAR int *files)
{
  int i;

  scm_pair(sv);
  files[0] = open("/dev/null", O_RDONLY | O_CLOEXEC);
  assert_return_code(files[0], errno);

  for (i = 1; i < TEST_SCM_MAX; i++)
    {
      files[i] = files[0];
    }
}

static void scm_close(FAR const int *sv, FAR const int *files)
{
  close(files[0]);
  close(sv[0]);
  close(sv[1]);
}

/****************************************************************************
 * Name: scm_fit
 *
 * Description:
 *   The number of files that fit into the space for one file.  The space is
 *   aligned, so it can be enough for two.
 *
 ****************************************************************************/

static int scm_fit(void)
{
  int fit = 1;

  while (CMSG_SPACE(sizeof(int) * (fit + 1)) == CMSG_SPACE(sizeof(int)))
    {
      fit++;
    }

  return fit;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_scm_lost_descriptor
 *
 * Description:
 *   The receiver has fewer free descriptors than files arrive.  It gets the
 *   first ones, and MSG_CTRUNC.  The files of the next message still come.
 *
 ****************************************************************************/

void test_local_scm_lost_descriptor(FAR void **state)
{
  int files[TEST_SCM_MAX];
  struct rlimit limit;
  struct rlimit old;
  bool lost;
  int count;
  int next;
  int sv[2];
  int n;

  scm_open(sv, files);

  /* The lowest free descriptor.  There is no free one below it. */

  next = dup(files[0]);
  assert_return_code(next, errno);
  assert_return_code(close(next), errno);
  assert_return_code(getrlimit(RLIMIT_NOFILE, &old), errno);

  for (n = 0; n <= 3; n++)
    {
      scm_send(sv[0], files, 3);
      scm_send(sv[0], files, 1);

      limit          = old;
      limit.rlim_cur = next + n;
      assert_return_code(setrlimit(RLIMIT_NOFILE, &limit), errno);
      count = scm_receive(sv[1], TEST_SCM_MAX, 0, &lost);
      assert_return_code(setrlimit(RLIMIT_NOFILE, &old), errno);

      assert_int_equal(count, n);
      assert_int_equal(lost, n < 3);

      assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, 0, &lost), 1);
      assert_false(lost);
    }

  scm_close(sv, files);
}

/****************************************************************************
 * Name: test_local_scm_lost_buffer
 *
 * Description:
 *   The buffer of the receiver is too small for the files of the message.
 *   It gets the ones that fit, and MSG_CTRUNC.  The files of the next
 *   message still come.
 *
 ****************************************************************************/

void test_local_scm_lost_buffer(FAR void **state)
{
  int files[TEST_SCM_MAX];
  int fit = scm_fit();
  bool lost;
  int sv[2];

  scm_open(sv, files);

  scm_send(sv[0], files, 3);
  scm_send(sv[0], files, 1);
  assert_int_equal(scm_receive(sv[1], 1, 0, &lost), fit);
  assert_true(lost);
  assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, 0, &lost), 1);
  assert_false(lost);

  /* All the files of a message wait if only a part of them fits behind the
   * ones of the message before it.
   */

  scm_send(sv[0], files, 1);
  scm_send(sv[0], files, 3);
  assert_int_equal(scm_receive(sv[1], 2, 0, &lost), 1);
  assert_false(lost);
  assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, 0, &lost), 3);
  assert_false(lost);

  scm_close(sv, files);
}

/****************************************************************************
 * Name: test_local_scm_lost_socket
 *
 * Description:
 *   The file that the receiver does not get is a local socket, and nobody
 *   else has it open.  recvmsg() closes it, so its peer gets the end of the
 *   stream.
 *
 ****************************************************************************/

void test_local_scm_lost_socket(FAR void **state)
{
  int files[TEST_SCM_MAX];
  int fit = scm_fit();
  bool closed;
  bool rest;
  bool lost;
  int count;
  int sv[2];
  int sp[2];

  scm_open(sv, files);
  scm_pair(sp);

  files[fit] = sp[0];
  scm_send(sv[0], files, fit + 1);
  close(sp[0]);
  count = scm_receive(sv[1], 1, 0, &lost);
  closed = scm_closed(sp[1]);

  /* Nothing may wait for this message */

  files[fit] = files[0];
  scm_send(sv[0], files, 1);
  assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, 0, &rest), 1);

  assert_int_equal(count, fit);
  assert_true(lost);
  assert_true(closed);

  close(sp[1]);
  scm_close(sv, files);
}

/****************************************************************************
 * Name: test_local_scm_lost_peek
 *
 * Description:
 *   MSG_PEEK gives the files, and the next call gives them again, also if
 *   the buffer was too small for MSG_PEEK.
 *
 ****************************************************************************/

void test_local_scm_lost_peek(FAR void **state)
{
  int files[TEST_SCM_MAX];
  int fit = scm_fit();
  bool lost;
  int sv[2];

  scm_open(sv, files);

  scm_send(sv[0], files, 3);
  assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, MSG_PEEK, &lost), 3);
  assert_false(lost);
  assert_int_equal(scm_receive(sv[1], 1, MSG_PEEK, &lost), fit);
  assert_true(lost);
  assert_int_equal(scm_receive(sv[1], TEST_SCM_MAX, 0, &lost), 3);
  assert_false(lost);

  scm_close(sv, files);
}

/****************************************************************************
 * Name: test_local_scm_lost_close
 *
 * Description:
 *   A socket closes, and a local socket that nobody else has open waits in
 *   it.  The peer of this one gets the end of the stream.
 *
 ****************************************************************************/

void test_local_scm_lost_close(FAR void **state)
{
  int sv[2];
  int sp[2];

  scm_pair(sv);
  scm_pair(sp);
  scm_send(sv[0], &sp[0], 1);
  close(sp[0]);
  close(sv[0]);
  assert_false(scm_closed(sp[1]));

  close(sv[1]);
  assert_true(scm_closed(sp[1]));
  close(sp[1]);
}

/****************************************************************************
 * Name: test_local_scm_lost_accept
 *
 * Description:
 *   The same for a listener that closes before it accepts the connection.
 *
 ****************************************************************************/

void test_local_scm_lost_accept(FAR void **state)
{
  struct sockaddr_un addr;
  socklen_t addrlen;
  int listener;
  int client;
  int sp[2];

  memset(&addr, 0, sizeof(addr));
  addr.sun_family = AF_LOCAL;
  addrlen = offsetof(struct sockaddr_un, sun_path) + 1 +
            snprintf(&addr.sun_path[1], sizeof(addr.sun_path) - 1,
                     "scmlost.%d", getpid());

  listener = socket(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(listener, errno);
  assert_return_code(bind(listener, (FAR struct sockaddr *)&addr, addrlen),
                     errno);
  assert_return_code(listen(listener, 1), errno);

  client = socket(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(client, errno);
  assert_return_code(connect(client, (FAR struct sockaddr *)&addr, addrlen),
                     errno);

  scm_pair(sp);
  scm_send(client, &sp[0], 1);
  close(sp[0]);
  assert_false(scm_closed(sp[1]));

  close(listener);
  assert_true(scm_closed(sp[1]));
  close(sp[1]);
  close(client);
}

/****************************************************************************
 * Name: test_local_scm_lost_nested
 *
 * Description:
 *   A socket waits in a socket that waits in a socket, and so on.  The close
 *   of the last one closes them all.
 *
 ****************************************************************************/

void test_local_scm_lost_nested(FAR void **state)
{
  int sv[2];
  int sp[2];
  int last;
  int i;

  scm_pair(sp);
  last = sp[0];

  for (i = 0; i < TEST_SCM_NEST; i++)
    {
      scm_pair(sv);
      scm_send(sv[0], &last, 1);
      close(last);
      close(sv[0]);
      last = sv[1];
    }

  assert_false(scm_closed(sp[1]));
  close(last);
  assert_true(scm_closed(sp[1]));
  close(sp[1]);
}

/****************************************************************************
 * Name: test_local_scm_lost_send
 *
 * Description:
 *   sendmsg() waits for space and then fails, because the receiver stops
 *   reading.  Meanwhile nobody else has the file open, so sendmsg() closes
 *   it.
 *
 ****************************************************************************/

void test_local_scm_lost_send(FAR void **state)
{
  struct scm_sender_s sender;
  struct sched_param param;
  pthread_attr_t attr;
  pthread_t thread;
  char byte = 'x';
  bool closed;
  int sv[2];
  int sp[2];

  scm_pair(sv);
  scm_pair(sp);

  while (send(sv[0], &byte, 1, MSG_DONTWAIT) == 1)
    {
    }

  assert_int_equal(errno, EAGAIN);

  /* The thread has a higher priority, so it waits in sendmsg() when this
   * one goes on.  The sleep is for a system with more than one CPU.
   */

  sender.sd   = sv[0];
  sender.file = sp[0];
  assert_int_equal(pthread_attr_init(&attr), 0);
  assert_int_equal(pthread_attr_setinheritsched(&attr,
                                                PTHREAD_EXPLICIT_SCHED), 0);
  assert_int_equal(sched_getparam(0, &param), 0);
  param.sched_priority++;
  assert_int_equal(pthread_attr_setschedparam(&attr, &param), 0);
  assert_int_equal(pthread_create(&thread, &attr, scm_sender, &sender), 0);
  pthread_attr_destroy(&attr);
  usleep(100000);

  close(sp[0]);
  closed = scm_closed(sp[1]);
  shutdown(sv[1], SHUT_RD);
  pthread_join(thread, NULL);

  assert_false(closed);
  assert_int_equal(sender.ret, -1);
  assert_int_equal(sender.errcode, EPIPE);
  assert_true(scm_closed(sp[1]));

  close(sp[1]);
  close(sv[0]);
  close(sv[1]);
}
