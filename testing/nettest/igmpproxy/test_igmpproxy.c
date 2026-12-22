/****************************************************************************
 * apps/testing/nettest/igmpproxy/test_igmpproxy.c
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

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <cmocka.h>

#include "test_igmpproxy.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PROXY_TEST(f) \
  cmocka_unit_test_setup_teardown(f, test_igmpproxy_setup, \
                                  test_igmpproxy_teardown)

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest igmpproxy_tests[] =
    {
      PROXY_TEST(test_igmpproxy_options),
      PROXY_TEST(test_igmpproxy_v2),
      PROXY_TEST(test_igmpproxy_leave),
      PROXY_TEST(test_igmpproxy_fastleave),
      PROXY_TEST(test_igmpproxy_expire),
      PROXY_TEST(test_igmpproxy_v3),
      PROXY_TEST(test_igmpproxy_ignored),
      PROXY_TEST(test_igmpproxy_full),
      PROXY_TEST(test_igmpproxy_exit),
      PROXY_TEST(test_igmpproxy_query),
      PROXY_TEST(test_igmpproxy_election),
      PROXY_TEST(test_igmpproxy_noquerier),
      PROXY_TEST(test_igmpproxy_noaddr),
#ifdef CONFIG_NETDEV_MULTIPLE_IPv4
      PROXY_TEST(test_igmpproxy_addrs),
#endif
    };

  return cmocka_run_group_tests(igmpproxy_tests, NULL, NULL);
}
