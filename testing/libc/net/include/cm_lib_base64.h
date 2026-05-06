/****************************************************************************
 * apps/testing/libc/net/include/cm_lib_base64.h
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

#ifndef __TESTING_CMOCKA_LIBC_NET_CM_LIB_BASE64_H
#define __TESTING_CMOCKA_LIBC_NET_CM_LIB_BASE64_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

void test_b64_ntop_normal(FAR void **state);
void test_b64_ntop_padding_one(FAR void **state);
void test_b64_ntop_padding_two(FAR void **state);
void test_b64_ntop_empty(FAR void **state);
void test_b64_ntop_buf_too_small(FAR void **state);
void test_b64_pton_normal(FAR void **state);
void test_b64_pton_with_padding(FAR void **state);
void test_b64_pton_invalid_char(FAR void **state);
void test_b64_pton_roundtrip(FAR void **state);

#endif /* __TESTING_CMOCKA_LIBC_NET_CM_LIB_BASE64_H */
