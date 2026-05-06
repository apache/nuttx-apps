/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetaddr.c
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

#include "cm_lib_inetaddr.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_addr_normal(FAR void **state)
{
  in_addr_t addr = inet_addr("192.168.1.1");

  /* 192.168.1.1 in network byte order */

  assert_int_equal(addr, htonl(0xc0a80101));
}

void test_inet_addr_loopback(FAR void **state)
{
  in_addr_t addr = inet_addr("127.0.0.1");

  assert_int_equal(addr, htonl(0x7f000001));
}

void test_inet_addr_broadcast(FAR void **state)
{
  in_addr_t addr = inet_addr("255.255.255.255");

  assert_int_equal(addr, INADDR_NONE);
}

void test_inet_addr_invalid(FAR void **state)
{
  in_addr_t addr = inet_addr("not_an_ip");

  assert_int_equal(addr, INADDR_NONE);
}
