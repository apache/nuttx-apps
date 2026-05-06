/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetntop.c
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

#include "cm_lib_inetntop.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_ntop_ipv4_normal(FAR void **state)
{
  struct in_addr addr;
  char buf[INET_ADDRSTRLEN];

  addr.s_addr = htonl(0xc0a80101); /* 192.168.1.1 */
  assert_non_null(inet_ntop(AF_INET, &addr, buf, sizeof(buf)));
  assert_string_equal(buf, "192.168.1.1");
}

void test_inet_ntop_ipv4_loopback(FAR void **state)
{
  struct in_addr addr;
  char buf[INET_ADDRSTRLEN];

  addr.s_addr = htonl(INADDR_LOOPBACK);
  assert_non_null(inet_ntop(AF_INET, &addr, buf, sizeof(buf)));
  assert_string_equal(buf, "127.0.0.1");
}

void test_inet_ntop_ipv4_buf_too_small(FAR void **state)
{
  struct in_addr addr;
  char buf[4]; /* too small */

  addr.s_addr = htonl(0xc0a80101);
  assert_null(inet_ntop(AF_INET, &addr, buf, sizeof(buf)));
  assert_int_equal(errno, ENOSPC);
}

void test_inet_ntop_ipv6_normal(FAR void **state)
{
  struct in6_addr addr;
  char buf[INET6_ADDRSTRLEN];

  memset(&addr, 0, sizeof(addr));

  /* 2001:0db8::1 */

  addr.s6_addr[0]  = 0x20;
  addr.s6_addr[1]  = 0x01;
  addr.s6_addr[2]  = 0x0d;
  addr.s6_addr[3]  = 0xb8;
  addr.s6_addr[15] = 0x01;

  assert_non_null(inet_ntop(AF_INET6, &addr, buf, sizeof(buf)));
  assert_string_equal(buf, "2001:db8::1");
}

void test_inet_ntop_ipv6_loopback(FAR void **state)
{
  struct in6_addr addr;
  char buf[INET6_ADDRSTRLEN];

  memset(&addr, 0, sizeof(addr));
  addr.s6_addr[15] = 1; /* ::1 */

  assert_non_null(inet_ntop(AF_INET6, &addr, buf, sizeof(buf)));
  assert_string_equal(buf, "::1");
}

void test_inet_ntop_invalid_af(FAR void **state)
{
  struct in_addr addr;
  char buf[INET_ADDRSTRLEN];

  addr.s_addr = 0;
  assert_null(inet_ntop(-1, &addr, buf, sizeof(buf)));
  assert_int_equal(errno, EAFNOSUPPORT);
}
