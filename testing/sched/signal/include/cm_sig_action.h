/****************************************************************************
 * apps/testing/sched/signal/include/cm_sig_action.h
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

#ifndef __TESTING_SCHED_SIGNAL_CM_SIG_ACTION_H
#define __TESTING_SCHED_SIGNAL_CM_SIG_ACTION_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int test_sig_action_setup(FAR void **state);
int test_sig_action_teardown(FAR void **state);

void test_sigaction_install_handler(FAR void **state);
void test_sigaction_handler_invoked(FAR void **state);
void test_sigaction_query_current(FAR void **state);
void test_sigaction_replace_handler(FAR void **state);
void test_sigaction_replace_handler_invoked(FAR void **state);
void test_sigaction_set_sig_ign(FAR void **state);
void test_sigaction_sig_ign_no_handler(FAR void **state);
void test_sigaction_set_sig_dfl(FAR void **state);
void test_sigaction_invalid_signo_negative(FAR void **state);
void test_sigaction_invalid_signo_above_max(FAR void **state);
void test_sigaction_invalid_signo_too_large(FAR void **state);
void test_sigaction_both_null(FAR void **state);
void test_sigaction_only_oact(FAR void **state);
void test_sigaction_with_mask(FAR void **state);
void test_sigaction_with_multiple_mask(FAR void **state);
void test_sigaction_with_sa_siginfo(FAR void **state);
void test_sigaction_multiple_signals(FAR void **state);
void test_sigaction_multiple_signals_invoked(FAR void **state);
void test_sigaction_consecutive_set(FAR void **state);
void test_sigaction_set_query_cycle(FAR void **state);

#endif /* __TESTING_SCHED_SIGNAL_CM_SIG_ACTION_H */
