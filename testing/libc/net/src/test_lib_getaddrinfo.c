/****************************************************************************
 * apps/testing/libc/net/src/test_lib_getaddrinfo.c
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
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "cm_lib_getaddrinfo.h"

#if defined(CONFIG_NETDB_GETADDRINFO_SORT) && defined(CONFIG_NET_LOOPBACK)

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_getaddrinfo_localhost_order
 *
 * Description:
 *   getaddrinfo() of "localhost" for AF_UNSPEC sorts the addresses by
 *   RFC 6724: ::1 (precedence 50) comes before 127.0.0.1 (precedence 35),
 *   as on Linux.
 *
 ****************************************************************************/

void test_getaddrinfo_localhost_order(FAR void **state)
{
  FAR struct sockaddr_in6 *sin6;
  FAR struct sockaddr_in *sin;
  struct addrinfo hints;
  FAR struct addrinfo *res;
  int ret;

  memset(&hints, 0, sizeof(hints));
  hints.ai_family   = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  ret = getaddrinfo("localhost", NULL, &hints, &res);
  assert_int_equal(ret, 0);
  assert_non_null(res);
  assert_non_null(res->ai_next);

  assert_int_equal(res->ai_family, AF_INET6);
  sin6 = (FAR struct sockaddr_in6 *)res->ai_addr;
  assert_memory_equal(&sin6->sin6_addr, &in6addr_loopback,
                      sizeof(in6addr_loopback));

  assert_int_equal(res->ai_next->ai_family, AF_INET);
  sin = (FAR struct sockaddr_in *)res->ai_next->ai_addr;
  assert_int_equal(sin->sin_addr.s_addr, htonl(INADDR_LOOPBACK));

  freeaddrinfo(res);
}

#endif /* CONFIG_NETDB_GETADDRINFO_SORT && CONFIG_NET_LOOPBACK */
