/****************************************************************************
 * apps/testing/libc/net/src/test_lib_etheraton.c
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
#include <net/ethernet.h>
#include <netinet/ether.h>

#include "cm_lib_etheraton.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_ether_aton_r_normal(FAR void **state)
{
  struct ether_addr addr;
  FAR struct ether_addr *ret;

  ret = ether_aton_r("00:1a:2b:3c:4d:5e", &addr);
  assert_non_null(ret);
  assert_int_equal(addr.ether_addr_octet[0], 0x00);
  assert_int_equal(addr.ether_addr_octet[1], 0x1a);
  assert_int_equal(addr.ether_addr_octet[2], 0x2b);
  assert_int_equal(addr.ether_addr_octet[3], 0x3c);
  assert_int_equal(addr.ether_addr_octet[4], 0x4d);
  assert_int_equal(addr.ether_addr_octet[5], 0x5e);
}

void test_ether_aton_r_invalid_char(FAR void **state)
{
  struct ether_addr addr;

  assert_null(ether_aton_r("gg:hh:ii:jj:kk:ll", &addr));
}

void test_ether_aton_r_missing_colon(FAR void **state)
{
  struct ether_addr addr;

  assert_null(ether_aton_r("001a2b3c4d5e", &addr));
}

void test_ether_aton_r_trailing_chars(FAR void **state)
{
  struct ether_addr addr;

  assert_null(ether_aton_r("00:1a:2b:3c:4d:5e:extra", &addr));
}

void test_ether_aton_r_all_zeros(FAR void **state)
{
  struct ether_addr addr;
  FAR struct ether_addr *ret;

  ret = ether_aton_r("00:00:00:00:00:00", &addr);
  assert_non_null(ret);
  assert_int_equal(addr.ether_addr_octet[0], 0x00);
  assert_int_equal(addr.ether_addr_octet[5], 0x00);
}
