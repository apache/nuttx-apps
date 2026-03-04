/****************************************************************************
 * apps/testing/sched/signal/cm_sched_signal_entry.c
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
#include <syslog.h>

#include "cm_sig_action.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  syslog(LOG_INFO, "cmocka_sched_signal: Starting 20 tests\n");

  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test_setup_teardown(test_sigaction_install_handler,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_handler_invoked,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_query_current,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_replace_handler,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_replace_handler_invoked,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_set_sig_ign,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_sig_ign_no_handler,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_set_sig_dfl,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_invalid_signo_negative,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_invalid_signo_above_max,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_invalid_signo_too_large,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_both_null,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_only_oact,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_with_mask,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_with_multiple_mask,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_with_sa_siginfo,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_multiple_signals,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_multiple_signals_invoked,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_consecutive_set,
      test_sig_action_setup, test_sig_action_teardown),
    cmocka_unit_test_setup_teardown(test_sigaction_set_query_cycle,
      test_sig_action_setup, test_sig_action_teardown),
  };

  return cmocka_run_group_tests(tests, NULL, NULL);
}
