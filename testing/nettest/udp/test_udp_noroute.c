/****************************************************************************
 * apps/testing/nettest/udp/test_udp_noroute.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#ifdef CONFIG_NET_TUN
#  include <nuttx/net/tun.h>
#endif

#include "test_udp.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NOROUTE_PORT  (TEST_UDP_PORT + 80)
#define NOROUTE_ADDR4 0xc0000201       /* 192.0.2.1, for documentation */
#define NOROUTE_TUN4  0x0a500001       /* 10.80.0.1/24 of the TUN device */
#define NOROUTE_COUNT 32               /* More than the write buffers */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: noroute_check
 *
 * Description:
 *   'ret' is the result of a send to an address that only the loopback
 *   device could take.  Skip the case when a device leads to the address.
 *
 ****************************************************************************/

static void noroute_check(ssize_t ret)
{
  int err = ret < 0 ? errno : 0;

  if (ret >= 0 || err == EHOSTUNREACH)
    {
      skip();
    }

  assert_int_equal(err, ENETUNREACH);
}

/****************************************************************************
 * Name: noroute_addr4
 ****************************************************************************/

static void noroute_addr4(FAR struct sockaddr_in *addr, uint32_t host,
                          int port)
{
  memset(addr, 0, sizeof(*addr));
  addr->sin_family      = AF_INET;
  addr->sin_port        = htons(port);
  addr->sin_addr.s_addr = htonl(host);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_udp_noroute_sendto4
 *
 * Description:
 *   sendto() to an address that no device leads to fails with ENETUNREACH,
 *   each time, and the socket can still send to 127.0.0.1.
 *
 ****************************************************************************/

void test_udp_noroute_sendto4(FAR void **state)
{
  struct sockaddr_in6 from;
  struct sockaddr_in addr;
  ssize_t ret;
  int err;
  int rd;
  int sd;
  int i;

  rd  = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  ret = test_udp_bind(rd, AF_INET, NOROUTE_PORT, &err);
  assert_return_code(ret, err);

  sd = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  noroute_addr4(&addr, NOROUTE_ADDR4, NOROUTE_PORT);
  for (i = 0; i < NOROUTE_COUNT; i++)
    {
      noroute_check(sendto(sd, "v4", 2, 0, (FAR struct sockaddr *)&addr,
                           sizeof(addr)));
    }

  noroute_addr4(&addr, INADDR_LOOPBACK, NOROUTE_PORT);
  ret = sendto(sd, "v4", 2, 0, (FAR struct sockaddr *)&addr, sizeof(addr));
  assert_return_code(ret, errno);
  usleep(TEST_UDP_WAIT_US);
  assert_int_equal(test_udp_recv(rd, &from), 2);
}

/****************************************************************************
 * Name: test_udp_noroute_sendto6
 *
 * Description:
 *   The same for 2001:db8::1, with and without MSG_DONTWAIT.
 *
 ****************************************************************************/

void test_udp_noroute_sendto6(FAR void **state)
{
  struct sockaddr_in6 addr;
  int sd;

  sd = test_udp_socket(state, AF_INET6, SOCK_DGRAM, -1, false);
  memset(&addr, 0, sizeof(addr));
  addr.sin6_family           = AF_INET6;
  addr.sin6_port             = htons(NOROUTE_PORT + 1);
  addr.sin6_addr.s6_addr[0]  = 0x20;
  addr.sin6_addr.s6_addr[1]  = 0x01;
  addr.sin6_addr.s6_addr[2]  = 0x0d;
  addr.sin6_addr.s6_addr[3]  = 0xb8;
  addr.sin6_addr.s6_addr[15] = 1;

  noroute_check(sendto(sd, "v6", 2, 0, (FAR struct sockaddr *)&addr,
                       sizeof(addr)));
  noroute_check(sendto(sd, "v6", 2, MSG_DONTWAIT,
                       (FAR struct sockaddr *)&addr, sizeof(addr)));
}

/****************************************************************************
 * Name: test_udp_noroute_connect4
 *
 * Description:
 *   connect() to such an address, or the send() after it, fails with
 *   ENETUNREACH.
 *
 ****************************************************************************/

void test_udp_noroute_connect4(FAR void **state)
{
  struct sockaddr_in addr;
  ssize_t ret;
  int sd;

  sd = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  noroute_addr4(&addr, NOROUTE_ADDR4, NOROUTE_PORT + 2);
  ret = connect(sd, (FAR struct sockaddr *)&addr, sizeof(addr));
  if (ret == 0)
    {
      ret = send(sd, "v4", 2, 0);
    }

  noroute_check(ret);
}

/****************************************************************************
 * Name: test_udp_noroute_any4
 *
 * Description:
 *   sendto() to 0.0.0.0 sends to 127.0.0.1, also when a device that is not
 *   the loopback device is up.
 *
 ****************************************************************************/

#ifdef CONFIG_NET_TUN
void test_udp_noroute_any4(FAR void **state)
{
  FAR struct test_udp_state_s *udp_state = *state;
  FAR struct sockaddr_in *sin;
  struct sockaddr_in6 from;
  struct sockaddr_in addr;
  struct ifreq ifr;
  ssize_t ret;
  int err;
  int rd;
  int sd;
  int fd;

  rd  = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  ret = test_udp_bind(rd, AF_INET, NOROUTE_PORT + 3, &err);
  assert_return_code(ret, err);
  sd = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);

  /* The teardown closes the TUN device with the sockets */

  fd = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  assert_return_code(fd, errno);
  udp_state->sd[udp_state->nsd++] = fd;

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN | IFF_NO_PI;
  ret = ioctl(fd, TUNSETIFF, (unsigned long)&ifr);
  assert_return_code(ret, errno);

  sin = (FAR struct sockaddr_in *)&ifr.ifr_addr;
  noroute_addr4(sin, NOROUTE_TUN4, 0);
  ret = ioctl(sd, SIOCSIFADDR, (unsigned long)&ifr);
  assert_return_code(ret, errno);
  sin->sin_addr.s_addr = htonl(0xffffff00);
  ret = ioctl(sd, SIOCSIFNETMASK, (unsigned long)&ifr);
  assert_return_code(ret, errno);
  ifr.ifr_flags = IFF_UP;
  ret = ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr);
  assert_return_code(ret, errno);

  noroute_addr4(&addr, INADDR_ANY, NOROUTE_PORT + 3);
  ret = sendto(sd, "v4", 2, 0, (FAR struct sockaddr *)&addr, sizeof(addr));
  assert_return_code(ret, errno);
  usleep(TEST_UDP_WAIT_US);
  assert_int_equal(test_udp_recv(rd, &from), 2);
}
#endif
