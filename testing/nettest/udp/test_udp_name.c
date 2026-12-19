/****************************************************************************
 * apps/testing/nettest/udp/test_udp_name.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "test_udp.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_UDP_SHORT 8     /* A buffer shorter than each address */
#define TEST_UDP_FILL  0xa5  /* The bytes after the buffer keep this */

/****************************************************************************
 * Private Types
 ****************************************************************************/

typedef int (*test_udp_name_t)(int sd, FAR struct sockaddr *addr,
                               FAR socklen_t *addrlen);

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Get the name with fn() into a big buffer, then into TEST_UDP_SHORT bytes:
 * the call succeeds, the short buffer gets the first bytes of the address,
 * the bytes after it do not change, and *addrlen gives the length of the
 * whole address.
 */

static void test_udp_name_check(int sd, test_udp_name_t fn,
                                socklen_t want)
{
  struct sockaddr_storage full;
  unsigned char buf[sizeof(struct sockaddr_storage)];
  socklen_t len;
  size_t i;
  int ret;

  memset(&full, 0, sizeof(full));
  len = sizeof(full);
  ret = fn(sd, (FAR struct sockaddr *)&full, &len);
  assert_return_code(ret, errno);
  assert_int_equal(len, want);

  memset(buf, TEST_UDP_FILL, sizeof(buf));
  len = TEST_UDP_SHORT;
  ret = fn(sd, (FAR struct sockaddr *)buf, &len);
  assert_return_code(ret, errno);
  assert_int_equal(len, want);
  assert_memory_equal(buf, &full, TEST_UDP_SHORT);

  for (i = TEST_UDP_SHORT; i < sizeof(buf); i++)
    {
      assert_int_equal(buf[i], TEST_UDP_FILL);
    }
}

/* A UDP socket of 'domain' on 'port', connected to the loopback address
 * and port + 1: check getsockname() and getpeername().
 */

static void test_udp_name_short(FAR void **state, int domain, int port)
{
  struct sockaddr_in6 to6;
  struct sockaddr_in to4;
  FAR struct sockaddr *to;
  socklen_t addrlen;
  int sd;
  int ret;
  int err;

  if (domain == AF_INET)
    {
      memset(&to4, 0, sizeof(to4));
      to4.sin_family      = AF_INET;
      to4.sin_port        = htons(port + 1);
      to4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      to      = (FAR struct sockaddr *)&to4;
      addrlen = sizeof(to4);
    }
  else
    {
      memset(&to6, 0, sizeof(to6));
      to6.sin6_family = AF_INET6;
      to6.sin6_port   = htons(port + 1);
      to6.sin6_addr   = in6addr_loopback;
      to      = (FAR struct sockaddr *)&to6;
      addrlen = sizeof(to6);
    }

  sd  = test_udp_socket(state, domain, SOCK_DGRAM, -1, false);
  ret = test_udp_bind(sd, domain, port, &err);
  assert_return_code(ret, err);
  ret = connect(sd, to, addrlen);
  assert_return_code(ret, errno);

  test_udp_name_check(sd, getsockname, addrlen);
  test_udp_name_check(sd, getpeername, addrlen);
}

/* A UDP socket of 'domain' that is not bound, connected to the loopback
 * address and 'port': getsockname() gives the loopback address, the
 * source of the datagrams to the peer, and a port.
 */

static void test_udp_name_source(FAR void **state, int domain, int port)
{
  struct sockaddr_in6 name6;
  struct sockaddr_in6 to6;
  struct sockaddr_in name4;
  struct sockaddr_in to4;
  socklen_t len;
  int sd;
  int ret;

  sd = test_udp_socket(state, domain, SOCK_DGRAM, -1, false);
  if (domain == AF_INET)
    {
      memset(&to4, 0, sizeof(to4));
      to4.sin_family      = AF_INET;
      to4.sin_port        = htons(port);
      to4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      ret = connect(sd, (FAR struct sockaddr *)&to4, sizeof(to4));
      assert_return_code(ret, errno);

      memset(&name4, 0, sizeof(name4));
      len = sizeof(name4);
      ret = getsockname(sd, (FAR struct sockaddr *)&name4, &len);
      assert_return_code(ret, errno);
      assert_int_equal(len, sizeof(name4));
      assert_int_equal(name4.sin_family, AF_INET);
      assert_int_equal(name4.sin_addr.s_addr, htonl(INADDR_LOOPBACK));
      assert_int_not_equal(name4.sin_port, 0);
    }
  else
    {
      memset(&to6, 0, sizeof(to6));
      to6.sin6_family = AF_INET6;
      to6.sin6_port   = htons(port);
      to6.sin6_addr   = in6addr_loopback;
      ret = connect(sd, (FAR struct sockaddr *)&to6, sizeof(to6));
      assert_return_code(ret, errno);

      memset(&name6, 0, sizeof(name6));
      len = sizeof(name6);
      ret = getsockname(sd, (FAR struct sockaddr *)&name6, &len);
      assert_return_code(ret, errno);
      assert_int_equal(len, sizeof(name6));
      assert_int_equal(name6.sin6_family, AF_INET6);
      assert_memory_equal(&name6.sin6_addr, &in6addr_loopback,
                          sizeof(in6addr_loopback));
      assert_int_not_equal(name6.sin6_port, 0);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_udp_name_short4
 *
 * Description:
 *   getsockname() and getpeername() of an AF_INET socket into a buffer of
 *   8 bytes: the first 8 bytes of the address, and the whole length.
 *
 ****************************************************************************/

void test_udp_name_short4(FAR void **state)
{
  test_udp_name_short(state, AF_INET, TEST_UDP_PORT + 40);
}

/****************************************************************************
 * Name: test_udp_name_short6
 *
 * Description:
 *   As test_udp_name_short4(), for an AF_INET6 socket.
 *
 ****************************************************************************/

void test_udp_name_short6(FAR void **state)
{
  test_udp_name_short(state, AF_INET6, TEST_UDP_PORT + 42);
}

/****************************************************************************
 * Name: test_udp_name_source4
 *
 * Description:
 *   getsockname() of an AF_INET socket that is not bound and is connected
 *   to 127.0.0.1: the source address 127.0.0.1, as on Linux.
 *
 ****************************************************************************/

void test_udp_name_source4(FAR void **state)
{
  test_udp_name_source(state, AF_INET, TEST_UDP_PORT + 44);
}

/****************************************************************************
 * Name: test_udp_name_source6
 *
 * Description:
 *   As test_udp_name_source4(), for an AF_INET6 socket and ::1.
 *
 ****************************************************************************/

void test_udp_name_source6(FAR void **state)
{
  test_udp_name_source(state, AF_INET6, TEST_UDP_PORT + 46);
}
