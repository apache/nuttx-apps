/****************************************************************************
 * apps/testing/nettest/tcp/test_tcp_pollout.c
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

/* POLLOUT of an idle TCP connection when other sockets use the I/O buffers.
 *
 * Datagrams that nobody reads take the free I/O buffers down to
 * CONFIG_IOB_THROTTLE, so the connection cannot send.  Then the datagrams
 * are read.  This is no event of the connection: it has nothing to send
 * and gets no ACK.  A thread that waits for POLLOUT must wake up all the
 * same.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <cmocka.h>

#include "test_tcp.h"
#include "utils.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_POLLOUT_WAIT   3000  /* ms, time for an event that must come */
#define TEST_POLLOUT_QUIET  300   /* ms, the network has nothing more to do */
#define TEST_POLLOUT_DGRAM  512   /* Bytes of a datagram */
#define TEST_POLLOUT_NDGRAM 4096  /* Limit of the datagrams */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct tcp_pollout_state_s
{
  int fds[3];         /* The listener, the client, the accepted socket */
  int udp;            /* Gets the datagrams that nobody reads */
  int epfd;
  pthread_t thread;
  bool started;       /* 'thread' runs */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: tcp_pollout_drain
 *
 * Description:
 *   Read all the datagrams.  Their I/O buffers are free again.
 *
 ****************************************************************************/

static void tcp_pollout_drain(FAR struct tcp_pollout_state_s *st)
{
  char buf[16];

  while (recv(st->udp, buf, sizeof(buf), MSG_DONTWAIT) >= 0)
    {
    }
}

/****************************************************************************
 * Name: tcp_pollout_thread
 *
 * Description:
 *   Read the datagrams while the main thread waits.
 *
 ****************************************************************************/

static FAR void *tcp_pollout_thread(FAR void *arg)
{
  usleep(TEST_POLLOUT_QUIET * 1000);
  tcp_pollout_drain(arg);
  return NULL;
}

/****************************************************************************
 * Name: tcp_pollout_writable
 *
 * Description:
 *   Return true if poll() reports POLLOUT for the socket 'fd' in 'ms'
 *   milliseconds.
 *
 ****************************************************************************/

static bool tcp_pollout_writable(int fd, int ms)
{
  struct pollfd pfd;
  int ret;

  pfd.fd      = fd;
  pfd.events  = POLLIN | POLLOUT;
  pfd.revents = 0;
  ret = poll(&pfd, 1, ms);
  assert_return_code(ret, errno);
  return ret == 1 && (pfd.revents & POLLOUT) != 0;
}

/****************************************************************************
 * Name: tcp_pollout_fill
 *
 * Description:
 *   Send datagrams that nobody reads, until no connection can send.  Skip
 *   the case if this does not happen (a limit of the receive buffer, or a
 *   large pool).  Ask the accepted socket: a poll() of the client would
 *   already make it wait for buffers.
 *
 ****************************************************************************/

static void tcp_pollout_fill(FAR struct tcp_pollout_state_s *st)
{
  struct sockaddr_in addr;
  socklen_t addrlen = sizeof(addr);
  FAR char *buf;
  int i;

  assert_return_code(getsockname(st->udp, (FAR struct sockaddr *)&addr,
                                 &addrlen), errno);
  buf = malloc(TEST_POLLOUT_DGRAM);
  assert_non_null(buf);
  memset(buf, 'u', TEST_POLLOUT_DGRAM);

  for (i = 0; i < TEST_POLLOUT_NDGRAM; i++)
    {
      if (sendto(st->udp, buf, TEST_POLLOUT_DGRAM, MSG_DONTWAIT,
                 (FAR struct sockaddr *)&addr, addrlen) < 0)
        {
          /* Let the loopback device work, then see if this was the end */

          usleep(TEST_POLLOUT_QUIET * 1000);
          if (!tcp_pollout_writable(st->fds[2], 0))
            {
              break;
            }
        }
    }

  free(buf);
  if (i == TEST_POLLOUT_NDGRAM)
    {
      skip();
    }
}

/****************************************************************************
 * Name: tcp_pollout_start
 ****************************************************************************/

static void tcp_pollout_start(FAR struct tcp_pollout_state_s *st)
{
  assert_int_equal(pthread_create(&st->thread, NULL, tcp_pollout_thread, st),
                   0);
  st->started = true;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_tcp_pollout_setup
 ****************************************************************************/

int test_tcp_pollout_setup(FAR void **state)
{
  FAR struct tcp_pollout_state_s *st = malloc(sizeof(*st));
  struct sockaddr_in addr;
  socklen_t addrlen = sizeof(addr);
  struct pollfd pfd;

  assert_non_null(st);
  st->fds[0]  = -1;
  st->fds[1]  = -1;
  st->fds[2]  = -1;
  st->udp     = -1;
  st->epfd    = -1;
  st->started = false;
  *state = st;

  st->fds[0] = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->fds[0], errno);
  nettest_lo_addr((FAR struct sockaddr *)&addr, AF_INET);
  addr.sin_port = 0;
  assert_return_code(bind(st->fds[0], (FAR struct sockaddr *)&addr,
                          sizeof(addr)), errno);
  assert_return_code(listen(st->fds[0], 1), errno);
  assert_return_code(getsockname(st->fds[0], (FAR struct sockaddr *)&addr,
                                 &addrlen), errno);

  st->fds[1] = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->fds[1], errno);
  assert_return_code(connect(st->fds[1], (FAR struct sockaddr *)&addr,
                             addrlen), errno);
  pfd.fd      = st->fds[0];
  pfd.events  = POLLIN;
  pfd.revents = 0;
  assert_int_equal(poll(&pfd, 1, TEST_POLLOUT_WAIT), 1);
  st->fds[2] = accept4(st->fds[0], NULL, NULL, SOCK_CLOEXEC);
  assert_return_code(st->fds[2], errno);

  st->udp = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->udp, errno);
  nettest_lo_addr((FAR struct sockaddr *)&addr, AF_INET);
  addr.sin_port = 0;
  assert_return_code(bind(st->udp, (FAR struct sockaddr *)&addr,
                          sizeof(addr)), errno);

  st->epfd = epoll_create1(EPOLL_CLOEXEC);
  assert_return_code(st->epfd, errno);
  return 0;
}

/****************************************************************************
 * Name: test_tcp_pollout_teardown
 ****************************************************************************/

int test_tcp_pollout_teardown(FAR void **state)
{
  FAR struct tcp_pollout_state_s *st = *state;
  int i;

  if (st->started)
    {
      pthread_join(st->thread, NULL);
    }

  if (st->epfd >= 0)
    {
      close(st->epfd);
    }

  if (st->udp >= 0)
    {
      tcp_pollout_drain(st);
      close(st->udp);
    }

  for (i = 0; i < 3; i++)
    {
      if (st->fds[i] >= 0)
        {
          close(st->fds[i]);
        }
    }

  free(st);
  return 0;
}

/****************************************************************************
 * Name: test_tcp_pollout_poll
 *
 * Description:
 *   poll() waits while the I/O buffers become free, and reports POLLOUT.
 *
 ****************************************************************************/

void test_tcp_pollout_poll(FAR void **state)
{
  FAR struct tcp_pollout_state_s *st = *state;

  tcp_pollout_fill(st);
  tcp_pollout_start(st);
  assert_true(tcp_pollout_writable(st->fds[1], TEST_POLLOUT_WAIT));
  assert_int_equal(send(st->fds[1], "x", 1, MSG_DONTWAIT), 1);
}

/****************************************************************************
 * Name: test_tcp_pollout_select
 *
 * Description:
 *   The same with select() for reading and writing, as a server with an
 *   answer to send does.
 *
 ****************************************************************************/

void test_tcp_pollout_select(FAR void **state)
{
  FAR struct tcp_pollout_state_s *st = *state;
  struct timeval tv;
  fd_set rfds;
  fd_set wfds;

  tcp_pollout_fill(st);
  tcp_pollout_start(st);

  FD_ZERO(&rfds);
  FD_ZERO(&wfds);
  FD_SET(st->fds[1], &rfds);
  FD_SET(st->fds[1], &wfds);
  tv.tv_sec  = TEST_POLLOUT_WAIT / 1000;
  tv.tv_usec = (TEST_POLLOUT_WAIT % 1000) * 1000;
  assert_int_equal(select(st->fds[1] + 1, &rfds, &wfds, NULL, &tv), 1);
  assert_true(FD_ISSET(st->fds[1], &wfds));
}

/****************************************************************************
 * Name: test_tcp_pollout_epollet
 *
 * Description:
 *   An EPOLLOUT | EPOLLET socket gets EAGAIN from send(), because there
 *   are no I/O buffers.  When they are free again, it is reported.
 *
 ****************************************************************************/

void test_tcp_pollout_epollet(FAR void **state)
{
  FAR struct tcp_pollout_state_s *st = *state;
  struct epoll_event ev;

  memset(&ev, 0, sizeof(ev));
  ev.events  = EPOLLOUT | EPOLLET;
  ev.data.fd = st->fds[1];
  assert_return_code(epoll_ctl(st->epfd, EPOLL_CTL_ADD, st->fds[1], &ev),
                     errno);
  assert_int_equal(epoll_wait(st->epfd, &ev, 1, TEST_POLLOUT_WAIT), 1);
  assert_true((ev.events & EPOLLOUT) != 0);

  tcp_pollout_fill(st);
  assert_int_equal(send(st->fds[1], "x", 1, MSG_DONTWAIT), -1);
  assert_int_equal(errno, EAGAIN);

  tcp_pollout_start(st);
  memset(&ev, 0, sizeof(ev));
  assert_int_equal(epoll_wait(st->epfd, &ev, 1, TEST_POLLOUT_WAIT), 1);
  assert_true((ev.events & EPOLLOUT) != 0);
}
