/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetntoa.c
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
#include <arpa/inet.h>
#include <netinet/in.h>

#include "cm_lib_inetntoa.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_ntoa_r_normal(FAR void **state)
{
  struct in_addr in;
  char buf[INET_ADDRSTRLEN];

  in.s_addr = htonl(0xc0a80101); /* 192.168.1.1 */
  assert_string_equal(inet_ntoa_r(in, buf, sizeof(buf)), "192.168.1.1");
}

void test_inet_ntoa_r_loopback(FAR void **state)
{
  struct in_addr in;
  char buf[INET_ADDRSTRLEN];

  in.s_addr = htonl(0x7f000001); /* 127.0.0.1 */
  assert_string_equal(inet_ntoa_r(in, buf, sizeof(buf)), "127.0.0.1");
}

void test_inet_ntoa_r_all_zeros(FAR void **state)
{
  struct in_addr in;
  char buf[INET_ADDRSTRLEN];

  in.s_addr = 0;
  assert_string_equal(inet_ntoa_r(in, buf, sizeof(buf)), "0.0.0.0");
}
