/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetnetwork.c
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
#include <arpa/inet.h>

#include "cm_lib_inetnetwork.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_network_normal(FAR void **state)
{
  in_addr_t net = inet_network("192.168.1.1");

  /* inet_network returns in host byte order */

  assert_int_equal(net, 0xc0a80101);
}

void test_inet_network_loopback(FAR void **state)
{
  in_addr_t net = inet_network("127.0.0.1");

  assert_int_equal(net, 0x7f000001);
}

void test_inet_network_invalid(FAR void **state)
{
  in_addr_t net = inet_network("not_valid");

  /* inet_network returns INADDR_NONE (0xffffffff) on error,
   * but in host byte order
   */

  assert_int_equal(net, NTOHL(INADDR_NONE));
}
