/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev_connect.c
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
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

#include "test_bindtodev.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BINDTODEV_NOCONN_MS 300       /* A connection does not come */
#define BINDTODEV_ETHHDR    14        /* An Ethernet header */

/****************************************************************************
 * Private Types
 ****************************************************************************/

/* What a socket does before connect() */

enum bindtodev_step_e
{
  BINDTODEV_NONE = 0,
  BINDTODEV_BIND_ANY,                 /* bind() to any address */
  BINDTODEV_BIND_DEV0,                /* bind() to the address of device 0 */
  BINDTODEV_OPT_DEV1,                 /* SO_BINDTODEVICE to device 1 */
  BINDTODEV_OPT_NONE                  /* SO_BINDTODEVICE to no device */
};

struct bindtodev_order_s
{
  uint8_t step[3];
  int     dev;                        /* The connection is on this device */
  int     addr;                       /* With the address of this device */
};

/* A connect() that waits for the address resolution */

struct bindtodev_resolve_s
{
  FAR struct bindtodev_s *st;
  int                     sd;
  int                     host;       /* The host number of the peer */
  volatile bool           done;
  int                     err;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct bindtodev_order_s g_orders[] =
{
  {
    { BINDTODEV_OPT_DEV1, BINDTODEV_NONE, BINDTODEV_NONE }, 1, 1
  },
  {
    { BINDTODEV_OPT_DEV1, BINDTODEV_BIND_ANY, BINDTODEV_NONE }, 1, 1
  },
  {
    { BINDTODEV_BIND_ANY, BINDTODEV_OPT_DEV1, BINDTODEV_NONE }, 1, 1
  },
  {
    { BINDTODEV_BIND_DEV0, BINDTODEV_OPT_DEV1, BINDTODEV_NONE }, 1, 0
  },
  {
    { BINDTODEV_OPT_DEV1, BINDTODEV_BIND_ANY, BINDTODEV_OPT_NONE }, 0, 0
  },
  {
    { BINDTODEV_OPT_DEV1, BINDTODEV_OPT_NONE, BINDTODEV_NONE }, 0, 0
  }
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Start to connect a socket to the peer on a device, which can be another
 * one than the device of the socket.  Returns 0 or an errno value.
 */

static int bindtodev_start(FAR struct bindtodev_s *st, int sd, int net,
                           int host)
{
  struct sockaddr_storage addr;
  socklen_t addrlen;

  test_bindtodev_addr(st, net, st->port, &addr, &addrlen);
  test_bindtodev_host(st, net, host, st->family == AF_INET ?
                      (FAR uint8_t *)
                      &((FAR struct sockaddr_in *)&addr)->sin_addr :
                      (FAR uint8_t *)
                      &((FAR struct sockaddr_in6 *)&addr)->sin6_addr);
  return connect(sd, (FAR struct sockaddr *)&addr, addrlen) < 0 ? errno : 0;
}

/* Wait for the end of connect().  Returns 0 or an errno value. */

static int bindtodev_result(int sd, int timeout_ms)
{
  socklen_t len = sizeof(int);
  struct pollfd pfd;
  int err;

  pfd.fd      = sd;
  pfd.events  = POLLOUT;
  pfd.revents = 0;
  if (poll(&pfd, 1, timeout_ms) <= 0)
    {
      return ETIMEDOUT;
    }

  assert_return_code(getsockopt(sd, SOL_SOCKET, SO_ERROR, &err, &len),
                     errno);
  return err;
}

/* No segment leaves on a device */

static void bindtodev_quiet(FAR struct bindtodev_s *st, int dev)
{
  assert_null(test_bindtodev_reply(st, dev, IPPROTO_TCP, 0));
}

/* The SYN of a socket leaves on a device, with a local address, to the peer
 * on device 0.  With answer, the peer sends its SYN-ACK there: the socket
 * is connected.
 */

static void bindtodev_expect_syn(FAR struct bindtodev_s *st, int sd, int dev,
                                 int addr, bool answer)
{
  FAR const uint8_t *syn;
  FAR uint8_t *tcp;
  uint8_t local[16];
  uint8_t peer[16];
  uint8_t port[2];
  uint32_t seq;
  int len;
  int i;

  len = test_bindtodev_host(st, addr, 1, local);
  test_bindtodev_host(st, 0, 2, peer);

  syn = test_bindtodev_reply(st, dev, IPPROTO_TCP, BINDTODEV_WAIT_MS);
  assert_non_null(syn);
  assert_int_equal(syn[13] & (BINDTODEV_SYN | BINDTODEV_RST | BINDTODEV_ACK),
                   BINDTODEV_SYN);
  assert_memory_equal(syn - 2 * len, local, len);
  assert_memory_equal(syn - len, peer, len);
  memcpy(port, syn, 2);
  seq = (((uint32_t)syn[4] << 24) | ((uint32_t)syn[5] << 16) |
         ((uint32_t)syn[6] << 8) | syn[7]) + 1;
  bindtodev_quiet(st, 1 - dev);

  if (answer)
    {
      /* The SYN-ACK, then a RST, which ends the connection */

      for (i = 0; i < 2; i++)
        {
          tcp     = test_bindtodev_header(st);
          memset(tcp, 0, 20);
          tcp[0]  = st->port >> 8;
          tcp[1]  = st->port & 0xff;
          memcpy(tcp + 2, port, 2);
          tcp[7]  = i;
          tcp[8]  = seq >> 24;
          tcp[9]  = seq >> 16;
          tcp[10] = seq >> 8;
          tcp[11] = seq;
          tcp[12] = 5 << 4;
          tcp[13] = BINDTODEV_ACK | (i == 0 ? BINDTODEV_SYN : BINDTODEV_RST);
          tcp[14] = 0x20;
          test_bindtodev_inject(st, dev, IPPROTO_TCP, peer, local, 20);
          if (i == 0)
            {
              assert_int_equal(bindtodev_result(sd, BINDTODEV_WAIT_MS), 0);
              bindtodev_quiet(st, 1 - dev);
            }
        }
    }
}

/* Is this frame a request for the link address of a peer on device 0?  An
 * ARP request, or a Neighbor Solicitation.
 */

static bool bindtodev_isrequest(FAR struct bindtodev_s *st, ssize_t len,
                                int host)
{
  FAR const uint8_t *eth = st->pkt;
  FAR const uint8_t *p = st->pkt + BINDTODEV_ETHHDR;
  uint8_t peer[16];
  int addrlen = test_bindtodev_host(st, 0, host, peer);

  if (st->family == AF_INET)
    {
      return len >= BINDTODEV_ETHHDR + 28 && eth[12] == 0x08 &&
             eth[13] == 0x06 && p[7] == 1 &&
             memcmp(p + 24, peer, addrlen) == 0;
    }

  return len >= BINDTODEV_ETHHDR + 64 && eth[12] == 0x86 &&
         eth[13] == 0xdd && p[6] == IPPROTO_ICMPV6 && p[40] == 135 &&
         memcmp(p + 48, peer, addrlen) == 0;
}

static FAR void *bindtodev_resolver(FAR void *arg)
{
  FAR struct bindtodev_resolve_s *res = arg;

  res->err  = bindtodev_start(res->st, res->sd, 0, res->host);
  res->done = true;
  return NULL;
}

/* Connect to a peer that does not answer the address resolution.  Returns
 * the only device that has the requests for its link address.
 */

static int bindtodev_resolve(FAR struct bindtodev_resolve_s *res)
{
  FAR struct bindtodev_s *st = res->st;
  int requests[BINDTODEV_NTUN];
  pthread_t thread;
  ssize_t len;
  int i;

  memset(requests, 0, sizeof(requests));
  res->host++;                        /* The last one has an entry now */
  res->done = false;
  assert_int_equal(pthread_create(&thread, NULL, bindtodev_resolver, res),
                   0);

  /* Take the frames, or the network waits with the next one */

  while (!res->done)
    {
      for (i = 0; i < BINDTODEV_NTUN; i++)
        {
          while ((len = read(st->tun[i], st->pkt, sizeof(st->pkt))) > 0)
            {
              if (bindtodev_isrequest(st, len, res->host))
                {
                  requests[i]++;
                }
            }
        }

      usleep(1000);
    }

  pthread_join(thread, NULL);
  assert_int_equal(res->err, EHOSTUNREACH);
  assert_true((requests[0] != 0) != (requests[1] != 0));
  return requests[1] != 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_bindtodev_connect_route
 *
 * Description:
 *   A socket that is bound to a device connects over it, with its address,
 *   also if the route to the peer is on another device.  The peer is not
 *   there: the socket is not connected.
 *
 ****************************************************************************/

void test_bindtodev_connect_route(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int sd;
  int i;

  for (i = 0; i < 2; i++)
    {
      sd = test_bindtodev_socket(st, SOCK_STREAM);
      assert_int_equal(test_bindtodev_option(sd, st->ifname[i]), 0);
      assert_int_equal(bindtodev_start(st, sd, 0, 2), EINPROGRESS);
      bindtodev_expect_syn(st, sd, i, i, false);
      assert_int_equal(bindtodev_result(sd, BINDTODEV_NOCONN_MS),
                       ETIMEDOUT);
      bindtodev_quiet(st, 1 - i);
      test_bindtodev_close(st, sd);
    }
}

/****************************************************************************
 * Name: test_bindtodev_connect_order
 *
 * Description:
 *   bind() and the option before connect(), in each order: the device is the
 *   one of the option at the time of connect().
 *
 ****************************************************************************/

void test_bindtodev_connect_order(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct sockaddr_storage addr;
  socklen_t addrlen;
  int sd;
  int i;
  int j;

  for (i = 0; i < sizeof(g_orders) / sizeof(g_orders[0]); i++)
    {
      /* The source address of an IPv6 segment is always one of the device
       * that sends it.
       */

      if (st->family == AF_INET6 && g_orders[i].dev != g_orders[i].addr)
        {
          continue;
        }

      sd = test_bindtodev_socket(st, SOCK_STREAM);
      for (j = 0; j < 3; j++)
        {
          test_bindtodev_addr(st, 0, 0, &addr, &addrlen);
          switch (g_orders[i].step[j])
            {
              case BINDTODEV_BIND_ANY:
                memset(&addr, 0, sizeof(addr));
                addr.ss_family = st->family;

                /* Fall through */

              case BINDTODEV_BIND_DEV0:
                assert_return_code(bind(sd, (FAR struct sockaddr *)&addr,
                                        addrlen), errno);
                break;

              case BINDTODEV_OPT_DEV1:
                assert_int_equal(test_bindtodev_option(sd, st->ifname[1]),
                                 0);
                break;

              case BINDTODEV_OPT_NONE:
                assert_int_equal(test_bindtodev_option(sd, ""), 0);
                break;

              default:
                break;
            }
        }

      assert_int_equal(bindtodev_start(st, sd, 0, 2), EINPROGRESS);

      /* Without IP forwarding, a device drops an answer to the address of
       * another one.
       */

      bindtodev_expect_syn(st, sd, g_orders[i].dev, g_orders[i].addr,
                           g_orders[i].dev == g_orders[i].addr);
      test_bindtodev_close(st, sd);
    }
}

/****************************************************************************
 * Name: test_bindtodev_connect_lo
 *
 * Description:
 *   A socket that is bound to the loopback device does not reach a peer on
 *   another device.
 *
 ****************************************************************************/

void test_bindtodev_connect_lo(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  FAR const uint8_t *syn;
  uint8_t addr[16];
  int len;
  int sd;

  sd = test_bindtodev_socket(st, SOCK_STREAM);
  assert_int_equal(test_bindtodev_option(sd, "lo"), 0);
  if (bindtodev_start(st, sd, 0, 2) == EINPROGRESS)
    {
      assert_int_not_equal(bindtodev_result(sd, BINDTODEV_NOCONN_MS), 0);
    }

  /* With IP forwarding, the network can send the SYN of the loopback device
   * to the peer.  Its source is not the address of the other device.
   */

  syn = test_bindtodev_reply(st, 0, IPPROTO_TCP, 0);
#ifndef CONFIG_NET_IPFORWARD
  assert_null(syn);
#endif
  if (syn != NULL)
    {
      len = test_bindtodev_host(st, 0, 1, addr);
      assert_memory_not_equal(syn - 2 * len, addr, len);
    }

  bindtodev_quiet(st, 1);
}

/****************************************************************************
 * Name: test_bindtodev_connect_gone
 *
 * Description:
 *   The device of the socket is down, and then it is gone: connect() fails
 *
 ****************************************************************************/

void test_bindtodev_connect_gone(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct ifreq ifr;
  int sd;

  sd = test_bindtodev_socket(st, SOCK_STREAM);
  assert_int_equal(test_bindtodev_option(sd, st->ifname[1]), 0);

  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, st->ifname[1], IFNAMSIZ);
  assert_return_code(ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr), errno);
  assert_int_equal(bindtodev_start(st, sd, 0, 2), ENETUNREACH);

  close(st->tun[1]);
  st->tun[1] = -1;
  assert_int_equal(bindtodev_start(st, sd, 0, 2), ENODEV);
  bindtodev_quiet(st, 0);

  assert_int_equal(test_bindtodev_option(sd, ""), 0);
  assert_int_equal(bindtodev_start(st, sd, 0, 2), EINPROGRESS);
  assert_non_null(test_bindtodev_reply(st, 0, IPPROTO_TCP,
                                       BINDTODEV_WAIT_MS));
}

/****************************************************************************
 * Name: test_bindtodev_connect_resolve
 *
 * Description:
 *   Two TAP devices are in the network of the peer.  Without the option
 *   connect() asks for the link address of the peer on the device of the
 *   route.  With the option it only asks on the device of the socket, also
 *   if the connect() before used another one.  Nobody answers, so connect()
 *   fails.
 *
 ****************************************************************************/

void test_bindtodev_connect_resolve(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  struct bindtodev_resolve_s res;
  int route;
  int i;

  memset(&res, 0, sizeof(res));
  res.st   = st;
  res.sd   = test_bindtodev_socket(st, SOCK_STREAM);
  res.host = 10;

  route = bindtodev_resolve(&res);
  for (i = 0; i < 2; i++)
    {
      assert_int_equal(test_bindtodev_option(res.sd, st->ifname[1 - route]),
                       0);
      assert_int_equal(bindtodev_resolve(&res), 1 - route);
      assert_int_equal(test_bindtodev_option(res.sd,
                                             i == 0 ? "" :
                                             st->ifname[route]), 0);
      assert_int_equal(bindtodev_resolve(&res), route);
    }
}
