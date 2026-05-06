/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetpton.c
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
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>
#include <string.h>
#include <errno.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#include "cm_lib_inetpton.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_pton_ipv4_normal(FAR void **state)
{
  struct in_addr addr;
  int ret;

  ret = inet_pton(AF_INET, "192.168.1.1", &addr);
  assert_int_equal(ret, 1);
  assert_int_equal(addr.s_addr, htonl(0xc0a80101));
}

void test_inet_pton_ipv4_invalid(FAR void **state)
{
  struct in_addr addr;
  int ret;

  ret = inet_pton(AF_INET, "999.999.999.999", &addr);
  assert_int_equal(ret, 0);
}

void test_inet_pton_ipv6_normal(FAR void **state)
{
  struct in6_addr addr;
  int ret;

  ret = inet_pton(AF_INET6, "2001:db8::1", &addr);
  assert_int_equal(ret, 1);
  assert_int_equal(addr.s6_addr[0], 0x20);
  assert_int_equal(addr.s6_addr[1], 0x01);
  assert_int_equal(addr.s6_addr[2], 0x0d);
  assert_int_equal(addr.s6_addr[3], 0xb8);
  assert_int_equal(addr.s6_addr[15], 0x01);
}

void test_inet_pton_ipv6_loopback(FAR void **state)
{
  struct in6_addr addr;
  int ret;

  ret = inet_pton(AF_INET6, "::1", &addr);
  assert_int_equal(ret, 1);
  assert_int_equal(addr.s6_addr[15], 0x01);

  /* All other bytes should be zero */

  assert_int_equal(addr.s6_addr[0], 0x00);
  assert_int_equal(addr.s6_addr[7], 0x00);
}

void test_inet_pton_ipv6_abbreviated(FAR void **state)
{
  struct in6_addr addr;
  int ret;

  ret = inet_pton(AF_INET6, "fe80::1", &addr);
  assert_int_equal(ret, 1);
  assert_int_equal(addr.s6_addr[0], 0xfe);
  assert_int_equal(addr.s6_addr[1], 0x80);
  assert_int_equal(addr.s6_addr[15], 0x01);
}

void test_inet_pton_invalid_af(FAR void **state)
{
  struct in_addr addr;
  int ret;

  ret = inet_pton(-1, "192.168.1.1", &addr);
  assert_int_equal(ret, -1);
  assert_int_equal(errno, EAFNOSUPPORT);
}
