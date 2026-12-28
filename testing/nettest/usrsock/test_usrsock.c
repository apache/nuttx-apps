/****************************************************************************
 * apps/testing/nettest/usrsock/test_usrsock.c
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

/* TCP sockets of a usrsock daemon, over the loopback of its network.  The
 * daemon can be the simulator (CONFIG_SIM_NETUSRSOCK), which uses the
 * sockets of the host.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <cmocka.h>

#include "test_usrsock.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest usrsock_tests[] =
    {
      cmocka_unit_test_setup_teardown(test_usrsock_poll_listen,
                                      test_usrsock_setup,
                                      test_usrsock_teardown),
      cmocka_unit_test_setup_teardown(test_usrsock_poll_connect,
                                      test_usrsock_setup,
                                      test_usrsock_teardown),
      cmocka_unit_test_setup_teardown(test_usrsock_poll_twice,
                                      test_usrsock_setup,
                                      test_usrsock_teardown),
    };

  return cmocka_run_group_tests(usrsock_tests, NULL, NULL);
}
