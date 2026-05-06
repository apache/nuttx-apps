/****************************************************************************
 * apps/testing/libc/net/src/test_lib_htonq.c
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

#include "cm_lib_htonq.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_htonq_normal(FAR void **state)
{
  uint64_t val = 0x0102030405060708ull;
  uint64_t net = htonq(val);

  assert_int_equal(ntohq(net), val);
}

void test_htonq_zero(FAR void **state)
{
  assert_int_equal(htonq(0), 0);
}

void test_htonq_max(FAR void **state)
{
  uint64_t val = 0xffffffffffffffffull;

  assert_int_equal(ntohq(htonq(val)), val);
}

void test_ntohq_roundtrip(FAR void **state)
{
  uint64_t val = 0xdeadbeefcafebabeull;

  assert_int_equal(ntohq(htonq(val)), val);
}
