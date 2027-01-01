/****************************************************************************
 * apps/games/sega_genesis/src/genesis_tcm.h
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
 * @file genesis_tcm.h
 * @brief Placement hints for the private Musashi build and shared renderer.
 */

#ifndef __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_TCM_H
#define __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_TCM_H

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/** @brief Place frequently executed code in instruction TCM. */

#define GENESIS_HOT __attribute__((section(".itcm")))

/** @brief Place CPU-local data in data TCM. */

#define GENESIS_LOCAL __attribute__((section(".dtcm")))

#endif /* __APPS_GAMES_SEGA_GENESIS_SRC_GENESIS_TCM_H */
