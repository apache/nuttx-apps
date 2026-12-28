/****************************************************************************
 * apps/testing/nettest/tun/test_tun_unread.c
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
#include <pthread.h>
#include <semaphore.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <nuttx/net/tun.h>

#include "test_tun.h"

#if defined(CONFIG_NET_UDP) && defined(CONFIG_NET_LOOPBACK) && \
    defined(CONFIG_NET_TCPBACKLOG)

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define UNREAD_SELF      0x0a500001  /* 10.80.0.1 is the TUN device */
#define UNREAD_PEER      0x0a500002
#define UNREAD_PORT_UDP  5080
#define UNREAD_PORT_TCP  5081
#define UNREAD_COUNT     (2 * CONFIG_IOB_NBUFFERS)
#define UNREAD_LONG      1000
#define UNREAD_TCP       1000        /* Data that the TCP connection sends */
#define UNREAD_WAIT_S    5           /* TCP over lo only needs some ms */
#define UNREAD_HDRLEN    28          /* The headers of IPv4 and UDP */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct unread_state_s
{
  int             tun;
  int             rx;         /* The UDP socket that nobody reads */
  int             listener;
  int             client;
  int             server;
  sem_t           done;       /* TCP is ready, or an error */
  FAR const char *volatile step;
  int             err;
  uint8_t         pkt[UNREAD_HDRLEN + UNREAD_LONG];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct unread_state_s g_unread;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void unread_addr(FAR struct sockaddr_in *addr, uint32_t ip, int port)
{
  memset(addr, 0, sizeof(*addr));
  addr->sin_family      = AF_INET;
  addr->sin_port        = htons(port);
  addr->sin_addr.s_addr = htonl(ip);
}

static void unread_put16(FAR uint8_t *p, uint16_t v)
{
  p[0] = v >> 8;
  p[1] = v & 0xff;
}

static void unread_put32(FAR uint8_t *p, uint32_t v)
{
  unread_put16(p, v >> 16);
  unread_put16(p + 2, v & 0xffff);
}

/* Datagram 'seq' comes from the network.  False if no I/O buffer is free. */

static bool unread_input(FAR struct unread_state_s *st, uint16_t seq,
                         size_t len)
{
  FAR uint8_t *p = st->pkt;
  uint32_t sum = 0;
  ssize_t ret;
  int i;

  memset(p, 0, UNREAD_HDRLEN);
  p[0] = 0x45;
  unread_put16(p + 2, UNREAD_HDRLEN + len);
  p[8] = 64;
  p[9] = IPPROTO_UDP;
  unread_put32(p + 12, UNREAD_PEER);
  unread_put32(p + 16, UNREAD_SELF);
  for (i = 0; i < 20; i += 2)
    {
      sum += (p[i] << 8) | p[i + 1];
    }

  sum = (sum & 0xffff) + (sum >> 16);
  unread_put16(p + 10, (uint16_t)~sum);

  unread_put16(p + 20, UNREAD_PORT_UDP);
  unread_put16(p + 22, UNREAD_PORT_UDP);
  unread_put16(p + 24, 8 + len);     /* No checksum */
  memcpy(p + UNREAD_HDRLEN, &seq, sizeof(seq));

  ret = write(st->tun, p, UNREAD_HDRLEN + len);
  if (ret < 0)
    {
      assert_int_equal(errno, EAGAIN);
      return false;
    }

  assert_int_equal(ret, UNREAD_HDRLEN + len);
  return true;
}

/* Read one datagram without waiting.  Returns its number, or -errno. */

static int unread_recv(FAR struct unread_state_s *st, size_t len)
{
  uint16_t seq;
  ssize_t ret;

  ret = recv(st->rx, st->pkt, sizeof(st->pkt), MSG_DONTWAIT);
  if (ret < 0)
    {
      return -errno;
    }

  assert_int_equal(ret, len);
  memcpy(&seq, st->pkt, sizeof(seq));
  return seq;
}

/* A new TCP connection over lo carries data.  It has its own thread, because
 * it can wait forever when no I/O buffer is free.
 */

static FAR void *unread_tcp(FAR void *arg)
{
  FAR struct unread_state_s *st = arg;
  struct sockaddr_in addr;
  uint8_t buf[UNREAD_TCP];
  size_t got;
  ssize_t ret;

  st->step = "connect";
  unread_addr(&addr, INADDR_LOOPBACK, UNREAD_PORT_TCP);
  if (connect(st->client, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
      goto out;
    }

  st->step = "accept";
  st->server = accept4(st->listener, NULL, NULL, SOCK_CLOEXEC);
  if (st->server < 0)
    {
      goto out;
    }

  st->step = "send";
  memset(buf, 'a', sizeof(buf));
  if (send(st->client, buf, sizeof(buf), 0) != sizeof(buf))
    {
      goto out;
    }

  st->step = "recv";
  for (got = 0; got < sizeof(buf); got += ret)
    {
      ret = recv(st->server, buf, sizeof(buf), 0);
      if (ret <= 0)
        {
          goto out;
        }
    }

  st->step = NULL;

out:
  st->err = errno;
  sem_post(&st->done);
  return NULL;
}

static void unread_open(FAR struct unread_state_s *st)
{
  struct sockaddr_in addr;
  struct ifreq ifr;
  int ret;

  st->tun = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  assert_return_code(st->tun, errno);
  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  ret = ioctl(st->tun, TUNSETIFF, (unsigned long)&ifr);
  assert_return_code(ret, errno);

  st->rx = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->rx, errno);
  unread_addr((FAR struct sockaddr_in *)&ifr.ifr_addr, UNREAD_SELF, 0);
  ret = ioctl(st->rx, SIOCSIFADDR, (unsigned long)&ifr);
  assert_return_code(ret, errno);
  unread_addr((FAR struct sockaddr_in *)&ifr.ifr_addr, 0xffffff00, 0);
  ret = ioctl(st->rx, SIOCSIFNETMASK, (unsigned long)&ifr);
  assert_return_code(ret, errno);
  ifr.ifr_flags = IFF_UP;
  ret = ioctl(st->rx, SIOCSIFFLAGS, (unsigned long)&ifr);
  assert_return_code(ret, errno);

  unread_addr(&addr, UNREAD_SELF, UNREAD_PORT_UDP);
  ret = bind(st->rx, (FAR struct sockaddr *)&addr, sizeof(addr));
  assert_return_code(ret, errno);

  st->client = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->client, errno);
  st->listener = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert_return_code(st->listener, errno);
  unread_addr(&addr, INADDR_LOOPBACK, UNREAD_PORT_TCP);
  ret = bind(st->listener, (FAR struct sockaddr *)&addr, sizeof(addr));
  assert_return_code(ret, errno);
  ret = listen(st->listener, 1);
  assert_return_code(ret, errno);
}

/* Nobody reads 'rx'.  More datagrams than there are I/O buffers come. */

static void unread_test(size_t len)
{
  FAR struct unread_state_s *st = &g_unread;
  struct timespec ts;
  pthread_t thread;
  bool connected;
  int count;
  int kept;
  int ret;

  unread_open(st);
  for (count = 0; count < UNREAD_COUNT; count++)
    {
      if (!unread_input(st, count, len))
        {
          break;
        }
    }

  /* The buffers that the datagrams left are enough for TCP */

  ret = pthread_create(&thread, NULL, unread_tcp, st);
  assert_int_equal(ret, 0);
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += UNREAD_WAIT_S;
  while ((ret = sem_timedwait(&st->done, &ts)) < 0 && errno == EINTR);
  connected = ret == 0 && st->step == NULL;
  if (!connected)
    {
      print_message("TCP %s in \"%s\"\n", ret < 0 ? "hangs" : "failed",
                    st->step);
    }

  /* The first datagrams were kept, in their order.  This also gives their
   * buffers back, so that TCP can end.
   */

  for (kept = 0; (ret = unread_recv(st, len)) == kept; kept++);

  pthread_join(thread, NULL);
  print_message("%d of %d datagrams of %zu bytes came, %d were kept\n",
                count, UNREAD_COUNT, len, kept);
  assert_true(connected);
  assert_int_equal(count, UNREAD_COUNT);
  assert_int_equal(ret, -EAGAIN);
  assert_true(kept > 0);

  /* Short datagrams can be packed, and then all of them can have space */

  if (len == UNREAD_LONG)
    {
      assert_true(kept < UNREAD_COUNT);
    }

  /* And new ones arrive again */

  assert_true(unread_input(st, UNREAD_COUNT, len));
  assert_int_equal(unread_recv(st, len), UNREAD_COUNT);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_tun_unread_setup, test_tun_unread_teardown
 ****************************************************************************/

int test_tun_unread_setup(FAR void **state)
{
  memset(&g_unread, 0, sizeof(g_unread));
  g_unread.tun      = -1;
  g_unread.rx       = -1;
  g_unread.listener = -1;
  g_unread.client   = -1;
  g_unread.server   = -1;
  g_unread.step     = "start";
  return sem_init(&g_unread.done, 0, 0);
}

int test_tun_unread_teardown(FAR void **state)
{
  close(g_unread.rx);
  close(g_unread.client);
  close(g_unread.server);
  close(g_unread.listener);
  close(g_unread.tun);
  return sem_destroy(&g_unread.done);
}

/****************************************************************************
 * Name: test_tun_unread_short
 ****************************************************************************/

void test_tun_unread_short(FAR void **state)
{
  unread_test(sizeof(uint16_t));
}

/****************************************************************************
 * Name: test_tun_unread_long
 ****************************************************************************/

void test_tun_unread_long(FAR void **state)
{
  unread_test(UNREAD_LONG);
}

#endif /* CONFIG_NET_UDP && CONFIG_NET_LOOPBACK && CONFIG_NET_TCPBACKLOG */
