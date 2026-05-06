/****************************************************************************
 * apps/testing/libc/net/src/test_lib_inetaton.c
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

#include "cm_lib_inetaton.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_inet_aton_normal(FAR void **state)
{
  struct in_addr inp;
  int ret;

  ret = inet_aton("192.168.1.1", &inp);
  assert_int_equal(ret, 1);
  assert_int_equal(inp.s_addr, htonl(0xc0a80101));
}

void test_inet_aton_loopback(FAR void **state)
{
  struct in_addr inp;
  int ret;

  ret = inet_aton("127.0.0.1", &inp);
  assert_int_equal(ret, 1);
  assert_int_equal(inp.s_addr, htonl(0x7f000001));
}

void test_inet_aton_invalid_alpha(FAR void **state)
{
  struct in_addr inp;
  int ret;

  ret = inet_aton("abc.def.ghi.jkl", &inp);
  assert_int_equal(ret, 0);
}

void test_inet_aton_too_many_dots(FAR void **state)
{
  struct in_addr inp;
  int ret;

  ret = inet_aton("1.2.3.4.5", &inp);
  assert_int_equal(ret, 0);
}

void test_inet_aton_value_overflow(FAR void **state)
{
  struct in_addr inp;
  int ret;

  ret = inet_aton("256.0.0.1", &inp);
  assert_int_equal(ret, 0);
}

void test_inet_aton_null_inp(FAR void **state)
{
  int ret;

  /* inet_aton with NULL inp should still parse and return 1 */

  ret = inet_aton("10.0.0.1", NULL);
  assert_int_equal(ret, 1);
}
