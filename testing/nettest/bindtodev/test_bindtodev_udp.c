/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev_udp.c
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
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <cmocka.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "test_bindtodev.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define BINDTODEV_UDPHDR    8         /* A UDP header */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* A datagram with one byte of data arrives on a device */

static void bindtodev_datagram(FAR struct bindtodev_s *st, int dev,
                               FAR const uint8_t *dest, char data)
{
  FAR uint8_t *udp = test_bindtodev_header(st);

  memset(udp, 0, BINDTODEV_UDPHDR);
  udp[0] = st->pport >> 8;
  udp[1] = st->pport & 0xff;
  udp[2] = st->port >> 8;
  udp[3] = st->port & 0xff;
  udp[5] = BINDTODEV_UDPHDR + 1;
  udp[8] = data;
  test_bindtodev_inject(st, dev, IPPROTO_UDP, NULL, dest,
                        BINDTODEV_UDPHDR + 1);
}

/* The socket gets one datagram with this data, or none if data is 0 */

static void bindtodev_expect(int sd, char data)
{
  char buf[4];
  ssize_t ret;

  if (data != 0)
    {
      ret = recv(sd, buf, sizeof(buf), MSG_DONTWAIT);
      assert_int_equal(ret, 1);
      assert_int_equal(buf[0], data);
    }

  ret = recv(sd, buf, sizeof(buf), MSG_DONTWAIT);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EAGAIN);
}

/* Two sockets on one port, each one bound to its own device */

static void bindtodev_sockets(FAR struct bindtodev_s *st, FAR int *sd)
{
  int on = 1;
  int i;

  for (i = 0; i < 2; i++)
    {
      sd[i] = test_bindtodev_socket(st, SOCK_DGRAM);
      assert_return_code(setsockopt(sd[i], SOL_SOCKET, SO_REUSEADDR, &on,
                                    sizeof(on)), errno);
      assert_int_equal(test_bindtodev_option(sd[i], st->ifname[i]), 0);
      assert_int_equal(test_bindtodev_bind(st, sd[i]), 0);
    }
}

/* A datagram on each device goes only to the socket of the device */

static void bindtodev_each(FAR struct bindtodev_s *st, FAR const int *sd,
                           FAR const uint8_t *dest)
{
  bindtodev_datagram(st, 0, dest, 'a');
  bindtodev_expect(sd[0], 'a');
  bindtodev_expect(sd[1], 0);
  bindtodev_datagram(st, 1, dest, 'b');
  bindtodev_expect(sd[0], 0);
  bindtodev_expect(sd[1], 'b');
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_bindtodev_udp_unicast
 *
 * Description:
 *   A UDP socket that is bound to a device gets only the datagrams that
 *   arrive on it.
 *
 ****************************************************************************/

void test_bindtodev_udp_unicast(FAR void **state)
{
  FAR struct bindtodev_s *st = *state;
  int swap[2];
  int sd[2];

  bindtodev_sockets(st, sd);
  bindtodev_each(st, sd, NULL);

  /* The other order of the sockets */

  assert_int_equal(test_bindtodev_option(sd[0], st->ifname[1]), 0);
  assert_int_equal(test_bindtodev_option(sd[1], st->ifname[0]), 0);
  swap[0] = sd[1];
  swap[1] = sd[0];
  bindtodev_each(st, swap, NULL);

  /* Nobody gets the datagrams of the other device */

  test_bindtodev_close(st, sd[1]);
  bindtodev_datagram(st, 0, NULL, 'c');
  bindtodev_expect(sd[0], 0);
  bindtodev_datagram(st, 1, NULL, 'd');
  bindtodev_expect(sd[0], 'd');

  /* Without a device the socket gets all */

  assert_int_equal(test_bindtodev_option(sd[0], ""), 0);
  bindtodev_datagram(st, 0, NULL, 'e');
  bindtodev_expect(sd[0], 'e');
  bindtodev_datagram(st, 1, NULL, 'f');
  bindtodev_expect(sd[0], 'f');
}

/****************************************************************************
 * Name: test_bindtodev_udp_multicast
 *
 * Description:
 *   The same for multicast: a group that is joined on the two devices, or
 *   the group of all nodes of IPv6.
 *
 ****************************************************************************/

void test_bindtodev_udp_multicast(FAR void **state)
{
  static const uint8_t allnodes[16] =
  {
    0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1
  };

#ifdef CONFIG_NET_IGMP
  static const uint8_t group[4] =
  {
    239, 1, 2, 3
  };

  struct sockaddr_storage addr;
  struct ip_mreq mreq;
  socklen_t addrlen;
  int i;
#endif

  FAR struct bindtodev_s *st = *state;
  int sd[2];

  bindtodev_sockets(st, sd);
  if (st->family == AF_INET6)
    {
      bindtodev_each(st, sd, allnodes);
      return;
    }

#ifdef CONFIG_NET_IGMP
  for (i = 0; i < 2; i++)
    {
      test_bindtodev_addr(st, i, 0, &addr, &addrlen);
      memcpy(&mreq.imr_multiaddr, group, sizeof(group));
      mreq.imr_interface = ((FAR struct sockaddr_in *)&addr)->sin_addr;
      assert_return_code(setsockopt(sd[i], IPPROTO_IP, IP_ADD_MEMBERSHIP,
                                    &mreq, sizeof(mreq)), errno);
    }

  bindtodev_each(st, sd, group);
#else
  skip();
#endif
}

/****************************************************************************
 * Name: test_bindtodev_udp_broadcast
 *
 * Description:
 *   The same for the broadcast addresses of IPv4
 *
 ****************************************************************************/

void test_bindtodev_udp_broadcast(FAR void **state)
{
#ifdef CONFIG_NET_BROADCAST
  static const uint8_t all[4] =
  {
    255, 255, 255, 255
  };

  FAR struct bindtodev_s *st = *state;
  uint8_t subnet[4] =
  {
    10, 78, 0, 255
  };

  int sd[2];
  int i;

  bindtodev_sockets(st, sd);
  bindtodev_each(st, sd, all);

  for (i = 0; i < 2; i++)
    {
      subnet[2] = i;
      bindtodev_datagram(st, i, subnet, 'c');
      bindtodev_expect(sd[i], 'c');
      bindtodev_expect(sd[1 - i], 0);
    }
#else
  skip();
#endif
}
