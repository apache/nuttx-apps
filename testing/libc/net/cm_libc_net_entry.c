/****************************************************************************
 * apps/testing/libc/net/cm_libc_net_entry.c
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

#include "cm_lib_etherntoa.h"
#include "cm_lib_etheraton.h"
#include "cm_lib_htonl.h"
#include "cm_lib_htons.h"
#include "cm_lib_htonq.h"
#include "cm_lib_inetaddr.h"
#include "cm_lib_inetaton.h"
#include "cm_lib_inetntoa.h"
#include "cm_lib_inetntop.h"
#include "cm_lib_inetpton.h"
#include "cm_lib_inetnetwork.h"
#include "cm_lib_base64.h"
#include "cm_lib_getaddrinfo.h"
#include "cm_lib_netdbent.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest libc_net_tests[] =
    {
      /* lib_etherntoa */

      cmocka_unit_test(test_ether_ntoa_r_normal),
      cmocka_unit_test(test_ether_ntoa_r_all_zeros),
      cmocka_unit_test(test_ether_ntoa_r_all_ff),

      /* lib_etheraton */

      cmocka_unit_test(test_ether_aton_r_normal),
      cmocka_unit_test(test_ether_aton_r_invalid_char),
      cmocka_unit_test(test_ether_aton_r_missing_colon),
      cmocka_unit_test(test_ether_aton_r_trailing_chars),
      cmocka_unit_test(test_ether_aton_r_all_zeros),

      /* lib_htonl */

      cmocka_unit_test(test_htonl_normal),
      cmocka_unit_test(test_htonl_zero),
      cmocka_unit_test(test_htonl_max),
      cmocka_unit_test(test_ntohl_normal),
      cmocka_unit_test(test_ntohl_roundtrip),

      /* lib_htons */

      cmocka_unit_test(test_htons_normal),
      cmocka_unit_test(test_htons_zero),
      cmocka_unit_test(test_htons_max),
      cmocka_unit_test(test_ntohs_normal),
      cmocka_unit_test(test_ntohs_roundtrip),

      /* lib_htonq */

      cmocka_unit_test(test_htonq_normal),
      cmocka_unit_test(test_htonq_zero),
      cmocka_unit_test(test_htonq_max),
      cmocka_unit_test(test_ntohq_roundtrip),

      /* lib_inetaddr */

      cmocka_unit_test(test_inet_addr_normal),
      cmocka_unit_test(test_inet_addr_loopback),
      cmocka_unit_test(test_inet_addr_broadcast),
      cmocka_unit_test(test_inet_addr_invalid),

      /* lib_inetaton */

      cmocka_unit_test(test_inet_aton_normal),
      cmocka_unit_test(test_inet_aton_loopback),
      cmocka_unit_test(test_inet_aton_invalid_alpha),
      cmocka_unit_test(test_inet_aton_too_many_dots),
      cmocka_unit_test(test_inet_aton_value_overflow),
      cmocka_unit_test(test_inet_aton_null_inp),

      /* lib_inetntoa */

      cmocka_unit_test(test_inet_ntoa_r_normal),
      cmocka_unit_test(test_inet_ntoa_r_loopback),
      cmocka_unit_test(test_inet_ntoa_r_all_zeros),

      /* lib_inetntop */

      cmocka_unit_test(test_inet_ntop_ipv4_normal),
      cmocka_unit_test(test_inet_ntop_ipv4_loopback),
      cmocka_unit_test(test_inet_ntop_ipv4_buf_too_small),
      cmocka_unit_test(test_inet_ntop_ipv6_normal),
      cmocka_unit_test(test_inet_ntop_ipv6_loopback),
      cmocka_unit_test(test_inet_ntop_invalid_af),

      /* lib_inetpton */

      cmocka_unit_test(test_inet_pton_ipv4_normal),
      cmocka_unit_test(test_inet_pton_ipv4_invalid),
      cmocka_unit_test(test_inet_pton_ipv6_normal),
      cmocka_unit_test(test_inet_pton_ipv6_loopback),
      cmocka_unit_test(test_inet_pton_ipv6_abbreviated),
      cmocka_unit_test(test_inet_pton_invalid_af),

      /* lib_inetnetwork */

      cmocka_unit_test(test_inet_network_normal),
      cmocka_unit_test(test_inet_network_loopback),
      cmocka_unit_test(test_inet_network_invalid),

      /* lib_base64 */

      cmocka_unit_test(test_b64_ntop_normal),
      cmocka_unit_test(test_b64_ntop_padding_one),
      cmocka_unit_test(test_b64_ntop_padding_two),
      cmocka_unit_test(test_b64_ntop_empty),
      cmocka_unit_test(test_b64_ntop_buf_too_small),
      cmocka_unit_test(test_b64_pton_normal),
      cmocka_unit_test(test_b64_pton_with_padding),
      cmocka_unit_test(test_b64_pton_invalid_char),
      cmocka_unit_test(test_b64_pton_roundtrip),

      /* lib_getaddrinfo */

#if defined(CONFIG_NETDB_GETADDRINFO_SORT) && defined(CONFIG_NET_LOOPBACK)
      cmocka_unit_test(test_getaddrinfo_localhost_order),
#endif

      /* lib_hostent, lib_servent, lib_netent */

#ifdef CONFIG_LIBC_NETDB
      cmocka_unit_test(test_getservent_table),
      cmocka_unit_test(test_getnetent_empty),
      cmocka_unit_test(test_gethostent_file),
#endif
    };

  return cmocka_run_group_tests(libc_net_tests, NULL, NULL);
}
