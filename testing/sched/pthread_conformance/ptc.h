/****************************************************************************
 * apps/testing/sched/pthread_conformance/ptc.h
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

#ifndef __APPS_TESTING_PTHREAD_CONFORMANCE_PTC_H
#define __APPS_TESTING_PTHREAD_CONFORMANCE_PTC_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdbool.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PTC_WATCHDOG_SEC 60
#define PTC_BUDGET_SEC   45

#define PTC_RC_PASS      0
#define PTC_RC_FAIL      1
#define PTC_RC_SKIP      2

#define PTC_CASE(case_name, case_fn) \
  { (case_name), (case_fn), true, 1 }

#define PTC_CASE_ITERS(case_name, case_fn, iters) \
  { (case_name), (case_fn), true, (iters) }

#define PTC_CASE_EXCLUDED(case_name, case_fn) \
  { (case_name), (case_fn), false, 1 }

/****************************************************************************
 * Public Types
 ****************************************************************************/

typedef int (*ptc_fn_t)(int iterations);

struct ptc_case
{
  const char *name;
  ptc_fn_t fn;
  bool default_run;
  int default_iters;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

void ptc_detail(const char *fmt, ...);

int ptc_cond_broadcast_race(int iterations);
int ptc_cond_broadcast_all(int iterations);
int ptc_cond_wait_signal(int iterations);
int ptc_cond_broadcast_livelock(int iterations);

int ptc_protect_uncontended(int iterations);
int ptc_protect_contended_boost(int iterations);
int ptc_protect_violation(int iterations);
int ptc_protect_nested(int iterations);
int ptc_protect_nested_out_of_order(int iterations);
int ptc_protect_unlock_no_tail(int iterations);
int ptc_protect_condwait(int iterations);
int ptc_protect_condtimedwait(int iterations);
int ptc_protect_timedlock_timeout(int iterations);
int ptc_protect_signal_blocked_locker(int iterations);
int ptc_protect_robust_owner_dead(int iterations);
int ptc_protect_setparam_while_holding(int iterations);
int ptc_getschedparam_base(int iterations);
int ptc_protect_timedlock_violation(int iterations);
int ptc_protect_timedlock_boost(int iterations);
int ptc_protect_held_cap(int iterations);

int ptc_setschedprio_lower_head(int iterations);
int ptc_setschedprio_raise_tail(int iterations);
int ptc_setschedprio_unchanged(int iterations);
int ptc_sched_setparam_tail(int iterations);
int ptc_peer_order_preserved(int iterations);

int ptc_inherit_basic(int iterations);
int ptc_inherit_chain(int iterations);
int ptc_inherit_chain_through_ceiling(int iterations);
int ptc_inherit_timeout(int iterations);
int ptc_inherit_mixed_protect(int iterations);
int ptc_protect_mixed_inherit(int iterations);
int ptc_inherit_counting_sem(int iterations);

int ptc_timer_psram_atomic_contention(int iterations);
int ptc_timer_clock_monotonic(int iterations);
int ptc_timer_sleep_storm(int iterations);
int ptc_timer_timedwait_cross(int iterations);
int ptc_timer_wd_cancel_race(int iterations);

#endif /* __APPS_TESTING_PTHREAD_CONFORMANCE_PTC_H */
