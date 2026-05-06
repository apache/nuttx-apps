/****************************************************************************
 * apps/testing/libc/net/src/test_lib_etherntoa.c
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

#include "cm_lib_etherntoa.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_ether_ntoa_r_normal(FAR void **state)
{
  struct ether_addr addr;
  char buf[18];

  addr.ether_addr_octet[0] = 0x00;
  addr.ether_addr_octet[1] = 0x1a;
  addr.ether_addr_octet[2] = 0x2b;
  addr.ether_addr_octet[3] = 0x3c;
  addr.ether_addr_octet[4] = 0x4d;
  addr.ether_addr_octet[5] = 0x5e;

  assert_string_equal(ether_ntoa_r(&addr, buf), "00:1a:2b:3c:4d:5e");
}

void test_ether_ntoa_r_all_zeros(FAR void **state)
{
  struct ether_addr addr;
  char buf[18];

  memset(&addr, 0, sizeof(addr));
  assert_string_equal(ether_ntoa_r(&addr, buf), "00:00:00:00:00:00");
}

void test_ether_ntoa_r_all_ff(FAR void **state)
{
  struct ether_addr addr;
  char buf[18];

  memset(&addr, 0xff, sizeof(addr));
  assert_string_equal(ether_ntoa_r(&addr, buf), "ff:ff:ff:ff:ff:ff");
}
