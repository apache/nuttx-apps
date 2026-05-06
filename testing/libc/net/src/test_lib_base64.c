/****************************************************************************
 * apps/testing/libc/net/src/test_lib_base64.c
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
#include <resolv.h>

#include "cm_lib_base64.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

void test_b64_ntop_normal(FAR void **state)
{
  const unsigned char src[] = "Man";
  char target[8];
  int ret;

  ret = b64_ntop(src, 3, target, sizeof(target));
  assert_int_equal(ret, 4);
  assert_string_equal(target, "TWFu");
}

void test_b64_ntop_padding_one(FAR void **state)
{
  /* "Ma" -> "TWE=" (1 byte padding) */

  const unsigned char src[] = "Ma";
  char target[8];
  int ret;

  ret = b64_ntop(src, 2, target, sizeof(target));
  assert_int_equal(ret, 4);
  assert_string_equal(target, "TWE=");
}

void test_b64_ntop_padding_two(FAR void **state)
{
  /* "M" -> "TQ==" (2 bytes padding) */

  const unsigned char src[] = "M";
  char target[8];
  int ret;

  ret = b64_ntop(src, 1, target, sizeof(target));
  assert_int_equal(ret, 4);
  assert_string_equal(target, "TQ==");
}

void test_b64_ntop_empty(FAR void **state)
{
  char target[4];
  int ret;

  ret = b64_ntop((const unsigned char *)"", 0, target, sizeof(target));
  assert_int_equal(ret, 0);
  assert_string_equal(target, "");
}

void test_b64_ntop_buf_too_small(FAR void **state)
{
  const unsigned char src[] = "Hello";
  char target[2]; /* too small */
  int ret;

  ret = b64_ntop(src, 5, target, sizeof(target));
  assert_int_equal(ret, -1);
}

void test_b64_pton_normal(FAR void **state)
{
  unsigned char target[4];
  int ret;

  ret = b64_pton("TWFu", target, sizeof(target));
  assert_int_equal(ret, 3);
  assert_memory_equal(target, "Man", 3);
}

void test_b64_pton_with_padding(FAR void **state)
{
  unsigned char target[4];
  int ret;

  ret = b64_pton("TWE=", target, sizeof(target));
  assert_int_equal(ret, 2);
  assert_memory_equal(target, "Ma", 2);
}

void test_b64_pton_invalid_char(FAR void **state)
{
  unsigned char target[4];
  int ret;

  ret = b64_pton("!@#$", target, sizeof(target));
  assert_int_equal(ret, -1);
}

void test_b64_pton_roundtrip(FAR void **state)
{
  const unsigned char original[] = "Hello, World!";
  char encoded[32];
  unsigned char decoded[32];
  int enc_len;
  int dec_len;

  enc_len = b64_ntop(original, strlen((const char *)original),
                     encoded, sizeof(encoded));
  assert_true(enc_len > 0);

  dec_len = b64_pton(encoded, decoded, sizeof(decoded));
  assert_int_equal(dec_len, (int)strlen((const char *)original));
  assert_memory_equal(decoded, original, dec_len);
}
