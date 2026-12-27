/****************************************************************************
 * apps/testing/nettest/local/test_local_pollhup.c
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

/* POLLHUP of a connected local stream socket for a poll() without events */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/socket.h>
#include <cmocka.h>

#include "test_local.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_POLLHUP_DELAY 200   /* ms before each step of the peer */
#define TEST_POLLHUP_WAIT  3000  /* ms, time for an event that must come */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *local_pollhup_close(FAR void *arg)
{
  FAR int *peer = arg;

  usleep(TEST_POLLHUP_DELAY * 1000);
  close(*peer);
  return NULL;
}

static FAR void *local_pollhup_shutdown(FAR void *arg)
{
  FAR int *peer = arg;

  usleep(TEST_POLLHUP_DELAY * 1000);
  shutdown(*peer, SHUT_WR);
  usleep(TEST_POLLHUP_DELAY * 1000);
  shutdown(*peer, SHUT_RD);
  return NULL;
}

/****************************************************************************
 * Name: local_pollhup_wait
 *
 * Description:
 *   Wait in poll() with no events on sv[0], while a thread that runs 'peer'
 *   ends the connection from sv[1].  Return the result of poll(), and the
 *   events in 'revents'.
 *
 ****************************************************************************/

static int local_pollhup_wait(FAR int *sv,
                              CODE FAR void *(*peer)(FAR void *arg),
                              FAR short *revents)
{
  struct pollfd pfd;
  pthread_t tid;
  int ret;

  pfd.fd      = sv[0];
  pfd.events  = 0;
  pfd.revents = 0;

  assert_int_equal(pthread_create(&tid, NULL, peer, &sv[1]), 0);
  ret = poll(&pfd, 1, TEST_POLLHUP_WAIT);
  pthread_join(tid, NULL);
  *revents = pfd.revents;
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_local_pollhup_close
 *
 * Description:
 *   poll() with no events reports POLLHUP when the peer closes its socket
 *   during the wait.
 *
 ****************************************************************************/

void test_local_pollhup_close(FAR void **state)
{
  short revents;
  int sv[2];
  int ret;

  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0, sv),
                     errno);
  ret = local_pollhup_wait(sv, local_pollhup_close, &revents);
  close(sv[0]);

  assert_int_equal(ret, 1);
  assert_int_equal(revents, POLLHUP);
}

/****************************************************************************
 * Name: test_local_pollhup_shutdown
 *
 * Description:
 *   The same when the peer shuts down one direction after the other.
 *
 ****************************************************************************/

void test_local_pollhup_shutdown(FAR void **state)
{
  short revents;
  int sv[2];
  int ret;

  assert_return_code(socketpair(AF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0, sv),
                     errno);
  ret = local_pollhup_wait(sv, local_pollhup_shutdown, &revents);
  close(sv[0]);
  close(sv[1]);

  assert_int_equal(ret, 1);
  assert_int_equal(revents, POLLHUP);
}
