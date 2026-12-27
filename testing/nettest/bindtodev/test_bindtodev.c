/****************************************************************************
 * apps/testing/nettest/bindtodev/test_bindtodev.c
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

#include "test_bindtodev.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* A case runs for each IP domain, with the domain in its name.  The TAP
 * cases have an Ethernet link.
 */

#define BINDTODEV_TEST(name, domain) \
  { \
    #name "_" #domain, name, test_bindtodev_setup_##domain, \
    test_bindtodev_teardown, NULL \
  }

#define BINDTODEV_TAPTEST(name, domain) \
  { \
    #name "_" #domain, name, test_bindtodev_setup_tap_##domain, \
    test_bindtodev_teardown, NULL \
  }

#define BINDTODEV_TESTS(domain) \
  BINDTODEV_TEST(test_bindtodev_tcp_device, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_two, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_order, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_late, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_change, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_pending, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_close, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_backlog, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_local, domain), \
  BINDTODEV_TEST(test_bindtodev_tcp_loopback, domain), \
  BINDTODEV_TEST(test_bindtodev_connect_route, domain), \
  BINDTODEV_TEST(test_bindtodev_connect_order, domain), \
  BINDTODEV_TEST(test_bindtodev_connect_lo, domain), \
  BINDTODEV_TEST(test_bindtodev_connect_gone, domain), \
  BINDTODEV_TEST(test_bindtodev_udp_unicast, domain), \
  BINDTODEV_TEST(test_bindtodev_udp_multicast, domain)

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 *
 * Description:
 *   Run the tests of SO_BINDTODEVICE
 *
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest bindtodev_tests[] =
    {
#ifdef CONFIG_NET_IPv4
      BINDTODEV_TESTS(ipv4),
      BINDTODEV_TEST(test_bindtodev_udp_broadcast, ipv4),
#  if defined(CONFIG_NET_ETHERNET) && defined(CONFIG_NET_ARP_SEND)
      BINDTODEV_TAPTEST(test_bindtodev_connect_resolve, ipv4),
#  endif
#endif
#ifdef CONFIG_NET_IPv6
      BINDTODEV_TESTS(ipv6),
#  if defined(CONFIG_NET_ETHERNET) && defined(CONFIG_NET_NEIGHBOR_SEND)
      BINDTODEV_TAPTEST(test_bindtodev_connect_resolve, ipv6),
#  endif
#endif
    };

  return cmocka_run_group_tests(bindtodev_tests, NULL, NULL);
}
