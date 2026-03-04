/****************************************************************************
 * apps/testing/sched/signal/src/test_sig_action.c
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
#include <signal.h>
#include <errno.h>
#include <unistd.h>
#include "cm_sig_action.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_SIGNO  SIGUSR1
#define TEST_SIGNO2 SIGUSR2

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile sig_atomic_t g_handler_called = 0;
static volatile int g_received_signo = 0;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void test_handler(int signo)
{
  g_handler_called = 1;
  g_received_signo = signo;
}

static void test_handler2(int signo)
{
  g_handler_called = 2;
  g_received_signo = signo;
}

static void reset_handler_state(void)
{
  g_handler_called = 0;
  g_received_signo = 0;
}

/****************************************************************************
 * Public Functions - Setup/Teardown
 ****************************************************************************/

int test_sig_action_setup(FAR void **state)
{
  reset_handler_state();
  return 0;
}

int test_sig_action_teardown(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_DFL;
  sigaction(TEST_SIGNO, &act, NULL);
  sigaction(TEST_SIGNO2, &act, NULL);
  reset_handler_state();
  return 0;
}

/****************************************************************************
 * Public Functions - Test Cases
 ****************************************************************************/

/* Test: install a custom signal handler */

void test_sigaction_install_handler(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
}

/* Test: installed handler is actually invoked on raise() */

void test_sigaction_handler_invoked(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
  assert_int_equal(raise(TEST_SIGNO), 0);
  assert_int_equal(g_handler_called, 1);
  assert_int_equal(g_received_signo, TEST_SIGNO);
}

/* Test: query current handler via oact without changing it */

void test_sigaction_query_current(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&oact, 0, sizeof(oact));
  assert_int_equal(sigaction(TEST_SIGNO, NULL, &oact), 0);
  assert_ptr_equal(oact.sa_handler, test_handler);
}

/* Test: replace handler and verify oact returns old handler */

void test_sigaction_replace_handler(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler2;
  sigemptyset(&act.sa_mask);
  memset(&oact, 0, sizeof(oact));
  assert_int_equal(sigaction(TEST_SIGNO, &act, &oact), 0);
  assert_ptr_equal(oact.sa_handler, test_handler);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler2);
}

/* Test: after replacing handler, new handler is invoked */

void test_sigaction_replace_handler_invoked(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler2;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  assert_int_equal(raise(TEST_SIGNO), 0);
  assert_int_equal(g_handler_called, 2);
}

/* Test: set SIG_IGN and verify oact returns previous handler */

void test_sigaction_set_sig_ign(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_IGN;
  sigemptyset(&act.sa_mask);
  memset(&oact, 0, sizeof(oact));
  assert_int_equal(sigaction(TEST_SIGNO, &act, &oact), 0);
  assert_ptr_equal(oact.sa_handler, test_handler);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, SIG_IGN);
}

/* Test: SIG_IGN suppresses signal delivery */

void test_sigaction_sig_ign_no_handler(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_IGN;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  assert_int_equal(raise(TEST_SIGNO), 0);
  assert_int_equal(g_handler_called, 0);
}

/* Test: set SIG_DFL and verify oact returns previous handler */

void test_sigaction_set_sig_dfl(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&act, 0, sizeof(act));
  act.sa_handler = SIG_DFL;
  sigemptyset(&act.sa_mask);
  memset(&oact, 0, sizeof(oact));
  assert_int_equal(sigaction(TEST_SIGNO, &act, &oact), 0);
  assert_ptr_equal(oact.sa_handler, test_handler);
}

/* Test: negative signal number returns EINVAL */

void test_sigaction_invalid_signo_negative(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(-1, &act, NULL), -1);
  assert_int_equal(errno, EINVAL);
}

/* Test: signal number MAX_SIGNO+1 returns EINVAL */

void test_sigaction_invalid_signo_above_max(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(MAX_SIGNO + 1, &act, NULL), -1);
  assert_int_equal(errno, EINVAL);
}

/* Test: signal number beyond NSIG returns EINVAL */

void test_sigaction_invalid_signo_too_large(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  assert_int_equal(sigaction(NSIG + 100, &act, NULL), -1);
  assert_int_equal(errno, EINVAL);
}

/* Test: both act and oact NULL is valid (no-op query) */

void test_sigaction_both_null(FAR void **state)
{
  assert_int_equal(sigaction(TEST_SIGNO, NULL, NULL), 0);
}

/* Test: query handler without modifying */

void test_sigaction_only_oact(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&oact, 0, sizeof(oact));
  assert_int_equal(sigaction(TEST_SIGNO, NULL, &oact), 0);
  assert_ptr_equal(oact.sa_handler, test_handler);
  assert_int_equal(raise(TEST_SIGNO), 0);
  assert_int_equal(g_handler_called, 1);
}

/* Test: sa_mask is stored and retrievable */

void test_sigaction_with_mask(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaddset(&act.sa_mask, TEST_SIGNO2);
  assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_true(sigismember(&oact.sa_mask, TEST_SIGNO2));
}

/* Test: multiple signals in sa_mask are all stored */

void test_sigaction_with_multiple_mask(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaddset(&act.sa_mask, TEST_SIGNO2);
  sigaddset(&act.sa_mask, SIGALRM);
  assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_true(sigismember(&oact.sa_mask, TEST_SIGNO2));
  assert_true(sigismember(&oact.sa_mask, SIGALRM));
}

/* Test: SA_SIGINFO flag is stored and retrievable */

void test_sigaction_with_sa_siginfo(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  act.sa_flags = SA_SIGINFO;
  assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_true((oact.sa_flags & SA_SIGINFO) != 0);
}

/* Test: independent handlers for two different signals */

void test_sigaction_multiple_signals(FAR void **state)
{
  struct sigaction act1;
  struct sigaction act2;
  struct sigaction oact;

  memset(&act1, 0, sizeof(act1));
  act1.sa_handler = test_handler;
  sigemptyset(&act1.sa_mask);
  sigaction(TEST_SIGNO, &act1, NULL);
  memset(&act2, 0, sizeof(act2));
  act2.sa_handler = test_handler2;
  sigemptyset(&act2.sa_mask);
  sigaction(TEST_SIGNO2, &act2, NULL);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO2, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler2);
}

/* Test: each signal invokes its own handler */

void test_sigaction_multiple_signals_invoked(FAR void **state)
{
  struct sigaction act;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler2;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO2, &act, NULL);
  reset_handler_state();
  raise(TEST_SIGNO);
  assert_int_equal(g_handler_called, 1);
  assert_int_equal(g_received_signo, TEST_SIGNO);
  reset_handler_state();
  raise(TEST_SIGNO2);
  assert_int_equal(g_handler_called, 2);
  assert_int_equal(g_received_signo, TEST_SIGNO2);
}

/* Test: consecutive sigaction calls — last one wins */

void test_sigaction_consecutive_set(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;
  int i;

  for (i = 0; i < 10; i++)
    {
      memset(&act, 0, sizeof(act));
      act.sa_handler = (i % 2 == 0) ? test_handler : test_handler2;
      sigemptyset(&act.sa_mask);
      assert_int_equal(sigaction(TEST_SIGNO, &act, NULL), 0);
    }

  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler2);
}

/* Test: set-query-set-query cycle maintains correct state */

void test_sigaction_set_query_cycle(FAR void **state)
{
  struct sigaction act;
  struct sigaction oact;

  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler);
  memset(&act, 0, sizeof(act));
  act.sa_handler = test_handler2;
  sigemptyset(&act.sa_mask);
  sigaction(TEST_SIGNO, &act, NULL);
  memset(&oact, 0, sizeof(oact));
  sigaction(TEST_SIGNO, NULL, &oact);
  assert_ptr_equal(oact.sa_handler, test_handler2);
}
