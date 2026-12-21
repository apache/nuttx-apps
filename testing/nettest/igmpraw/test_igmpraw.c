/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw.c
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

#include "test_igmpraw.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest igmpraw_tests[] =
    {
      cmocka_unit_test_setup_teardown(test_igmpraw_create,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_unsupported,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_receive,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_filter,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_truncate,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_two,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_blocked,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_blocked_igmp,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_blocked_icmp,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_icmp_addr,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_close,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_poll,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_send_query,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_send_ttl,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_send_device,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_send_errors,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
#ifdef CONFIG_NET_IPFORWARD_MULTICAST
      cmocka_unit_test_setup_teardown(test_igmpraw_mroute_owner,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_mroute_filter,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
      cmocka_unit_test_setup_teardown(test_igmpraw_mroute_host,
                                      test_igmpraw_setup,
                                      test_igmpraw_teardown),
#endif
    };

  return cmocka_run_group_tests(igmpraw_tests, NULL, NULL);
}
