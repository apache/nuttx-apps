/****************************************************************************
 * apps/system/perf-tools/builtin/perf-args.h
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

#ifndef __APPS_SYSTEM_PERF_TOOLS_BUILTIN_PERF_ARGS_H
#define __APPS_SYSTEM_PERF_TOOLS_BUILTIN_PERF_ARGS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <stdbool.h>
#include <stdint.h>

/****************************************************************************
 * Public Definitions
 ****************************************************************************/

enum args_type_e
{
  STAT_ARGS_NONE = 0,
  STAT_ARGS_ALL = 1 << 0,
  STAT_ARGS_CPU = 1 << 1,
  STAT_ARGS_EVENT = 1 << 2,
  STAT_ARGS_TASK = 1 << 3,
  STAT_ARGS_FORK = 1 << 4,
  STAT_ARGS_HELP = 1 << 5,
};

struct stat_args_s
{
  int type;
  int cpu;
  int pid;
  FAR char *events;
  FAR char *cmd;
  FAR char **cmd_args;
  int cmd_nr;
  int sec;
  bool call_chain;
  uint32_t buffer_size;
  uint64_t sample_period;
  FAR char *out_file;
};

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int perf_parse_option(int argc, FAR char **argv,
                      FAR struct stat_args_s *stat_args);

#endif /* __APPS_SYSTEM_PERF_TOOLS_BUILTIN_PERF_ARGS_H */
