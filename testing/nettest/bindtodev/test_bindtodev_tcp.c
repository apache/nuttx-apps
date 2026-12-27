/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev_tcp.c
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
#include <poll.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "test_bindtodev.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BINDTODEV_TCPHDR    20        /* A TCP header without options */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void bindtodev_put32(FAR uint8_t *p, uint32_t v)
{
  p[0] = v >> 24;
  p[1] = v >> 16;
  p[2] = v >> 8;
  p[3] = v;
}

/* Send a segment of a peer, with a string as the data */

static void bindtodev_send(FAR struct bindtodev_s *st,
                           FAR struct bindtodev_peer_s *peer, uint8_t flags,
                           FAR const char *data)
{
  FAR uint8_t *tcp = test_bindtodev_header(st);
  int len = strlen(data);

  memset(tcp, 0, BINDTODEV_TCPHDR);
  tcp[0]  = peer->pport >> 8;
  tcp[1]  = peer->pport & 0xff;
  tcp[2]  = st->port >> 8;
  tcp[3]  = st->port & 0xff;
  bindtodev_put32(tcp + 4, peer->seq);
  bindtodev_put32(tcp + 8, peer->ack);
  tcp[12] = (BINDTODEV_TCPHDR / 4) << 4;
  tcp[13] = flags;
  tcp[14] = 0x20;                     /* A window of 8192 bytes */
  memcpy(tcp + BINDTODEV_TCPHDR, data, len);
  test_bindtodev_inject(st, peer->dev, IPPROTO_TCP, NULL, NULL,
                        BINDTODEV_TCPHDR + len);
  peer->seq += len;
}

/* A new peer sends a SYN on a device.  Returns true if the answer is a
 * SYN-ACK, and false if it is a RST.
 */

static bool bindtodev_syn(FAR struct bindtodev_s *st,
                          FAR struct bindtodev_peer_s *peer, int dev)
{
  FAR const uint8_t *tcp;
  uint8_t flags;

  peer->dev   = dev;
  peer->pport = ++st->pport;
  peer->seq   = (uint32_t)peer->pport << 8;
  peer->ack   = 0;
  bindtodev_send(st, peer, BINDTODEV_SYN, "");
  peer->seq++;

  do
    {
      tcp = test_bindtodev_reply(st, dev, IPPROTO_TCP, BINDTODEV_WAIT_MS);
      assert_non_null(tcp);
    }
  while (((tcp[2] << 8) | tcp[3]) != peer->pport);

  flags = tcp[13] & (BINDTODEV_SYN | BINDTODEV_RST | BINDTODEV_ACK);
  if (flags == (BINDTODEV_SYN | BINDTODEV_ACK))
    {
      peer->ack = (((uint32_t)tcp[4] << 24) | ((uint32_t)tcp[5] << 16) |
                   ((uint32_t)tcp[6] << 8) | tcp[7]) + 1;
      return true;
    }

  assert_int_equal(flags, BINDTODEV_RST | BINDTODEV_ACK);
  return false;
}

/* The last segment of the handshake */

static void bindtodev_ack(FAR struct bindtodev_s *st,
                          FAR struct bindtodev_peer_s *peer)
{
  bindtodev_send(st, peer, BINDTODEV_ACK, "");
}

/* No connection waits for accept() */

static void bindtodev_nobody(int listener)
{
  assert_int_equal(accept(listener, NULL, NULL), -1);
  assert_int_equal(errno, EAGAIN);
}

/* The listener has the connection of the peer, and no other.  Data of the
 * peer arrives on it.
 */

static void bindtodev_accept(FAR struct bindtodev_s *st, int listener,
                             FAR struct bindtodev_peer_s *peer)
{
  struct sockaddr_storage addr;
  socklen_t addrlen = sizeof(addr);
  char buf[8];
  ssize_t ret;
  int sd;

  sd = accept(listener, (FAR struct sockaddr *)&addr, &addrlen);
  assert_return_code(sd, errno);

  bindtodev_send(st, peer, BINDTODEV_ACK, "data");
  ret = recv(sd, buf, sizeof(buf), MSG_DONTWAIT);

  /* End the connection now: it does not stay in FIN_WAIT_1 */

  bindtodev_send(st, peer, BINDTODEV_RST | BINDTODEV_ACK, "");
  close(sd);

  assert_int_equal(ret, 4);
  assert_memory_equal(buf, "data", 4);
  assert_int_equal(st->family == AF_INET ?
                   ((FAR struct sockaddr_in *)&addr)->sin_port :
                   ((FAR struct sockaddr_in6 *)&addr)->sin6_port,
                   htons(peer->pport));
  bindtodev_nobody(listener);
}

/* A connection that arrives on a device goes to this listener */

static void bindtodev_connect(FAR struct bindtodev_s *st, int dev,
                              int listener)
{
  struct bindtodev_peer_s peer;

  assert_true(bindtodev_syn(st, &peer, dev));
  bindtodev_ack(st, &peer);
  bindtodev_accept(st, listener, &peer);
}

/* A SYN that arrives on a device gets a RST */

static void bindtodev_refused(FAR struct bindtodev_s *st, int dev)
{
  struct bindtodev_peer_s peer;

  assert_false(bindtodev_syn(st, &peer, dev));
}

/* Connect a socket of this host to an address of it.  With ifname, the
 * socket is bound to that device.  Returns 0 or an errno value.
 */

static int bindtodev_client(FAR struct bindtodev_s *st,
                            FAR const char *ifname,
                            FAR const struct sockaddr_storage *addr,
                            socklen_t addrlen)
{
  socklen_t len = sizeof(int);
  struct pollfd pfd;
  int err = 0;
  int sd;

  sd = test_bindtodev_socket(st, SOCK_STREAM);
  if (ifname != NULL)
    {
      assert_int_equal(test_bindtodev_option(sd, ifname), 0);
    }

  if (connect(sd, (FAR const struct sockaddr *)addr, addrlen) < 0)
    {
      err = errno;
    }

  if (err == EINPROGRESS)
    {
      pfd.fd      = sd;
      pfd.events  = POLLOUT;
      pfd.revents = 0;
      err         = ETIMEDOUT;
      if (poll(&pfd, 1, BINDTODEV_WAIT_MS) > 0)
        {
          assert_return_code(getsockopt(sd, SOL_SOCKET, SO_ERROR, &err,
                                        &len), errno);
        }
    }

  test_bindtodev_close(st, sd);
  return err;
}

/* The listener has a connection of this host */

static void bindtodev_accept_client(int listener)
{
  struct pollfd pfd;
  int sd;

  pfd.fd      = listener;
  pfd.events  = POLLIN;
  pfd.revents = 0;
  assert_int_equal(poll(&pfd, 1, BINDTODEV_WAIT_MS), 1);
  sd = accept(listener, NULL, NULL);
  assert_return_code(sd, errno);
  close(sd);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_bindtodev_tcp_device
 *
 * Description:
 *   A listener that is bound to a device gets the connections that arrive on
 *   it.  A SYN on another device gets a RST, as on a port without a
 *   listener.
 *
 ****************************************************************************/

void test_bindtodev_tcp_device(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int sd;

  bindtodev_refused(st, 0);
  sd = test_bindtodev_listener(st, st->ifname[0]);
  bindtodev_connect(st, 0, sd);
  bindtodev_refused(st, 1);
  bindtodev_nobody(sd);
  bindtodev_connect(st, 0, sd);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_two
 *
 * Description:
 *   Listeners on one port that are bound to different devices each get the
 *   connections of their device, also if the port has a connection on the
 *   other device.  Another listener on the port is refused (EADDRINUSE): on
 *   the same device, and without a device.
 *
 ****************************************************************************/

void test_bindtodev_tcp_two(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct bindtodev_peer_s peer;
  int sd[3];

  sd[0] = test_bindtodev_listener(st, st->ifname[0]);
  assert_true(bindtodev_syn(st, &peer, 0));
  bindtodev_ack(st, &peer);

  sd[1] = test_bindtodev_listener(st, st->ifname[1]);
  bindtodev_accept(st, sd[0], &peer);
  bindtodev_connect(st, 0, sd[0]);
  bindtodev_nobody(sd[1]);
  bindtodev_connect(st, 1, sd[1]);
  bindtodev_nobody(sd[0]);

  sd[2] = test_bindtodev_socket(st, SOCK_STREAM);
  assert_int_equal(test_bindtodev_bind(st, sd[2]), EADDRINUSE);
  assert_int_equal(test_bindtodev_option(sd[2], st->ifname[1]), 0);
  assert_int_equal(test_bindtodev_bind(st, sd[2]), EADDRINUSE);

  /* A listener without a device takes the port on all devices */

  test_bindtodev_close(st, sd[0]);
  test_bindtodev_close(st, sd[1]);
  sd[0] = test_bindtodev_listener(st, "");
  assert_int_equal(test_bindtodev_bind(st, sd[2]), EADDRINUSE);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_order
 *
 * Description:
 *   A listener that is bound to the device goes before one that is not
 *   bound, in both orders of listen().
 *
 ****************************************************************************/

void test_bindtodev_tcp_order(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int bound;
  int any;
  int i;

  for (i = 0; i < 2; i++)
    {
      /* bind() does not accept the two at the same time: remove the device
       * of one after the listen().
       */

      if (i == 0)
        {
          bound = test_bindtodev_listener(st, st->ifname[0]);
          any   = test_bindtodev_listener(st, st->ifname[1]);
        }
      else
        {
          any   = test_bindtodev_listener(st, st->ifname[1]);
          bound = test_bindtodev_listener(st, st->ifname[0]);
        }

      assert_int_equal(test_bindtodev_option(any, ""), 0);
      bindtodev_connect(st, 0, bound);
      bindtodev_nobody(any);
      bindtodev_connect(st, 1, any);
      bindtodev_nobody(bound);

      /* listen() again only changes the backlog */

      assert_return_code(listen(any, 2), errno);
      assert_return_code(listen(bound, 2), errno);

      test_bindtodev_close(st, bound);
      bindtodev_connect(st, 0, any);
      test_bindtodev_close(st, any);
    }
}

/****************************************************************************
 * Name: test_bindtodev_tcp_late
 *
 * Description:
 *   The device is set after bind() and before listen(): listen() checks it
 *
 ****************************************************************************/

void test_bindtodev_tcp_late(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int on = 1;
  int sd[2];
  int i;

  for (i = 0; i < 2; i++)
    {
      sd[i] = test_bindtodev_socket(st, SOCK_STREAM);
      assert_return_code(setsockopt(sd[i], SOL_SOCKET, SO_REUSEADDR, &on,
                                    sizeof(on)), errno);
      assert_int_equal(test_bindtodev_bind(st, sd[i]), 0);
      assert_int_equal(test_bindtodev_option(sd[i], st->ifname[0]), 0);
    }

  assert_return_code(listen(sd[0], 4), errno);
  assert_int_equal(listen(sd[1], 4), -1);
  assert_int_equal(errno, EADDRINUSE);

  assert_int_equal(test_bindtodev_option(sd[1], ""), 0);
  assert_int_equal(listen(sd[1], 4), -1);
  assert_int_equal(errno, EADDRINUSE);

  assert_int_equal(test_bindtodev_option(sd[1], st->ifname[1]), 0);
  assert_return_code(listen(sd[1], 4), errno);
  bindtodev_connect(st, 0, sd[0]);
  bindtodev_connect(st, 1, sd[1]);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_change
 *
 * Description:
 *   The device is set, changed and removed while the socket listens.  The
 *   next SYN finds the new device.
 *
 ****************************************************************************/

void test_bindtodev_tcp_change(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int sd;

  sd = test_bindtodev_listener(st, "");
  bindtodev_connect(st, 0, sd);
  bindtodev_connect(st, 1, sd);

  assert_int_equal(test_bindtodev_option(sd, st->ifname[0]), 0);
  bindtodev_connect(st, 0, sd);
  bindtodev_refused(st, 1);

  assert_int_equal(test_bindtodev_option(sd, st->ifname[1]), 0);
  bindtodev_refused(st, 0);
  bindtodev_connect(st, 1, sd);

  assert_int_equal(test_bindtodev_option(sd, ""), 0);
  bindtodev_connect(st, 0, sd);
  bindtodev_connect(st, 1, sd);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_pending
 *
 * Description:
 *   The device of the listener changes between the SYN and the last ACK, and
 *   a new listener takes its place.  The connection goes to the listener
 *   that answered the SYN.
 *
 ****************************************************************************/

void test_bindtodev_tcp_pending(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct bindtodev_peer_s peer;
  int on = 1;
  int sd[2];
  int i;

  for (i = 0; i < 2; i++)
    {
      sd[i] = test_bindtodev_socket(st, SOCK_STREAM);
      assert_return_code(setsockopt(sd[i], SOL_SOCKET, SO_REUSEADDR, &on,
                                    sizeof(on)), errno);
      assert_int_equal(test_bindtodev_option(sd[i], st->ifname[0]), 0);
    }

  assert_int_equal(test_bindtodev_bind(st, sd[0]), 0);
  assert_return_code(listen(sd[0], 4), errno);
  assert_true(bindtodev_syn(st, &peer, 0));

  assert_int_equal(test_bindtodev_option(sd[0], st->ifname[1]), 0);
  assert_int_equal(test_bindtodev_bind(st, sd[1]), 0);
  assert_return_code(listen(sd[1], 4), errno);

  bindtodev_ack(st, &peer);
  bindtodev_nobody(sd[1]);
  bindtodev_accept(st, sd[0], &peer);
  bindtodev_connect(st, 0, sd[1]);
  bindtodev_connect(st, 1, sd[0]);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_close
 *
 * Description:
 *   close() of a listener ends the handshakes that it began, and not the
 *   ones of the listener on another device.
 *
 ****************************************************************************/

void test_bindtodev_tcp_close(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct bindtodev_peer_s peer[2];
  FAR const uint8_t *tcp;
  int sd[2];

  sd[0] = test_bindtodev_listener(st, st->ifname[0]);
  sd[1] = test_bindtodev_listener(st, st->ifname[1]);
  assert_true(bindtodev_syn(st, &peer[0], 0));
  assert_true(bindtodev_syn(st, &peer[1], 1));
  test_bindtodev_close(st, sd[0]);

  bindtodev_ack(st, &peer[1]);
  bindtodev_accept(st, sd[1], &peer[1]);

  bindtodev_ack(st, &peer[0]);
  tcp = test_bindtodev_reply(st, 0, IPPROTO_TCP, BINDTODEV_WAIT_MS);
  assert_non_null(tcp);
  assert_int_equal(tcp[13] & BINDTODEV_RST, BINDTODEV_RST);
  bindtodev_nobody(sd[1]);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_backlog
 *
 * Description:
 *   A handshake on one device does not take the place of one on another
 *   device: each listener has its own backlog.
 *
 ****************************************************************************/

void test_bindtodev_tcp_backlog(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct bindtodev_peer_s peer[2];
  int sd[2];
  int i;

  for (i = 0; i < 2; i++)
    {
      sd[i] = test_bindtodev_listener(st, st->ifname[i]);
      assert_return_code(listen(sd[i], 1), errno);
    }

  assert_true(bindtodev_syn(st, &peer[0], 0));
  assert_true(bindtodev_syn(st, &peer[1], 1));
  for (i = 0; i < 2; i++)
    {
      bindtodev_ack(st, &peer[i]);
      bindtodev_accept(st, sd[i], &peer[i]);
    }
}

/****************************************************************************
 * Name: test_bindtodev_tcp_local
 *
 * Description:
 *   A program of this host connects to the address of a device.  A listener
 *   that is bound to this device gets the connection.  One that is bound to
 *   another device or to the loopback device does not.
 *
 ****************************************************************************/

void test_bindtodev_tcp_local(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct sockaddr_storage addr;
  socklen_t addrlen;
  int sd;

  sd = test_bindtodev_listener(st, st->ifname[0]);
  test_bindtodev_addr(st, 0, st->port, &addr, &addrlen);
  assert_int_equal(bindtodev_client(st, NULL, &addr, addrlen), 0);
  bindtodev_accept_client(sd);

  test_bindtodev_addr(st, 1, st->port, &addr, &addrlen);
  assert_int_equal(bindtodev_client(st, NULL, &addr, addrlen),
                   ECONNREFUSED);

  assert_int_equal(test_bindtodev_option(sd, "lo"), 0);
  assert_int_equal(bindtodev_client(st, NULL, &addr, addrlen),
                   ECONNREFUSED);
  bindtodev_nobody(sd);
}

/****************************************************************************
 * Name: test_bindtodev_tcp_loopback
 *
 * Description:
 *   A connection over the loopback device arrives on this device: to the
 *   loopback address, and to the address of another device.
 *
 ****************************************************************************/

void test_bindtodev_tcp_loopback(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct sockaddr_storage addr;
  socklen_t addrlen;
  int sd;

  test_bindtodev_addr(st, 0, st->port, &addr, &addrlen);
  if (st->family == AF_INET)
    {
      ((FAR struct sockaddr_in *)&addr)->sin_addr.s_addr =
        htonl(INADDR_LOOPBACK);
    }
  else
    {
      ((FAR struct sockaddr_in6 *)&addr)->sin6_addr = in6addr_loopback;
    }

  sd = test_bindtodev_listener(st, st->ifname[0]);
  assert_int_equal(bindtodev_client(st, NULL, &addr, addrlen), ECONNREFUSED);
  assert_int_equal(bindtodev_client(st, "lo", &addr, addrlen), ECONNREFUSED);
  bindtodev_nobody(sd);

  assert_int_equal(test_bindtodev_option(sd, "lo"), 0);
  assert_int_equal(bindtodev_client(st, NULL, &addr, addrlen), 0);
  bindtodev_accept_client(sd);
  assert_int_equal(bindtodev_client(st, "lo", &addr, addrlen), 0);
  bindtodev_accept_client(sd);
  bindtodev_refused(st, 0);

#ifdef CONFIG_NET_IPFORWARD
  /* Without IP forwarding, a device drops a packet to the address of
   * another one.  With it, IPv6 answers with the address of the device.
   */

  if (st->family == AF_INET)
    {
      test_bindtodev_addr(st, 0, st->port, &addr, &addrlen);
      assert_int_equal(bindtodev_client(st, "lo", &addr, addrlen), 0);
      bindtodev_accept_client(sd);

      assert_int_equal(test_bindtodev_option(sd, st->ifname[0]), 0);
      assert_int_not_equal(bindtodev_client(st, "lo", &addr, addrlen), 0);
      bindtodev_nobody(sd);
    }
#endif
}
