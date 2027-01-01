/****************************************************************************
 * apps/games/sega_genesis/tools/test_profile.c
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

/**
 * @file test_profile.c
 * @brief Verify counter rollover and exclusion of presentation waits.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <assert.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define CONFIG_GAMES_SEGA_GENESIS_PROFILE 1

/****************************************************************************
 * Private Data
 ****************************************************************************/

static uint32_t ticks;
#define GENESIS_TICKS() ticks

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include "genesis_profile.h"
struct genesis_profile_data genesis_metrics;

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(void)
{
  ticks = UINT32_MAX - 4;
  genesis_profile_start();
  ticks = 5;
  genesis_phase(GP_VIDEO);
  ticks += 4;
  genesis_phase(GP_WAIT);
  ticks += 80;
  genesis_phase(GP_VIDEO);
  ticks += 6;
  genesis_phase(GP_CPU);
  assert(genesis_metrics.cost[GP_CPU] == 10);
  assert(genesis_metrics.cost[GP_VIDEO] == 10);
  assert(genesis_metrics.cost[GP_WAIT] == 80);
  genesis_profile_report(1000000, 60, 30, 30, 1, 200);
  genesis_profile_start();
  assert(!genesis_metrics.cost[GP_CPU]);
}
