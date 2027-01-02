/****************************************************************************
 * apps/testing/nettest/local/test_local.c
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

#include "test_local.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_LOCAL_RECV(f) \
  cmocka_unit_test_setup_teardown(f, test_local_recv_setup, \
                                  test_local_recv_teardown)

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest local_tests[] =
    {
      cmocka_unit_test(test_local_scm_rights),
#if defined(CONFIG_NET_LOCAL_STREAM) && defined(CONFIG_NET_SOCKOPTS)
      cmocka_unit_test(test_local_accept_rcvtimeo),
#endif
#ifdef CONFIG_NET_LOCAL_STREAM
      cmocka_unit_test(test_local_listen_connected),
      cmocka_unit_test(test_local_pollhup_close),
      cmocka_unit_test(test_local_pollhup_shutdown),
      TEST_LOCAL_RECV(test_local_recv_dontwait_close),
      TEST_LOCAL_RECV(test_local_recv_dontwait_shutdown),
      TEST_LOCAL_RECV(test_local_recv_dontwait_accept),
      TEST_LOCAL_RECV(test_local_recv_nonblock_close),
      TEST_LOCAL_RECV(test_local_recv_dontwait_peek),
      TEST_LOCAL_RECV(test_local_recv_dontwait_iov),
      TEST_LOCAL_RECV(test_local_recv_peek_length),
      TEST_LOCAL_RECV(test_local_recv_nonblock_peek),
      cmocka_unit_test(test_local_scm_lost_descriptor),
      cmocka_unit_test(test_local_scm_lost_buffer),
      cmocka_unit_test(test_local_scm_lost_socket),
      cmocka_unit_test(test_local_scm_lost_peek),
      cmocka_unit_test(test_local_scm_lost_close),
      cmocka_unit_test(test_local_scm_lost_accept),
      cmocka_unit_test(test_local_scm_lost_nested),
      cmocka_unit_test(test_local_scm_lost_send),
#endif
#ifdef CONFIG_TESTING_NET_LOCAL_PEERCRED
      cmocka_unit_test(test_local_peercred_pair),
      cmocka_unit_test(test_local_peercred_unconn),
      cmocka_unit_test(test_local_peercred_listen),
#  ifdef CONFIG_ARCH_HAVE_FORK
      cmocka_unit_test(test_local_peercred_fork),
      cmocka_unit_test(test_local_peercred_accept),
#  endif
#endif
    };

  return cmocka_run_group_tests(local_tests, test_local_group_setup,
                                test_local_group_teardown);
}
