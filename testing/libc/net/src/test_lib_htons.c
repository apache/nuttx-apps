/****************************************************************************
 * apps/testing/libc/net/src/test_lib_htons.c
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

#include "cm_lib_htons.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_htons_normal(FAR void **state)
{
  uint16_t val = 0x0102;
  uint16_t net = htons(val);

  assert_int_equal(ntohs(net), val);
}

void test_htons_zero(FAR void **state)
{
  assert_int_equal(htons(0), 0);
}

void test_htons_max(FAR void **state)
{
  assert_int_equal(htons(0xffff), ntohs(0xffff));
}

void test_ntohs_normal(FAR void **state)
{
  uint16_t net = htons(0xaabb);

  assert_int_equal(ntohs(net), 0xaabb);
}

void test_ntohs_roundtrip(FAR void **state)
{
  uint16_t val = 0x1234;

  assert_int_equal(ntohs(htons(val)), val);
}
