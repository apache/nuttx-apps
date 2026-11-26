/****************************************************************************
 * apps/system/perf-tools/builtin/stat.c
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

#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/param.h>
#include <sys/wait.h>

#include <nuttx/perf.h>
#include <nuttx/clock.h>

#include "builtin.h"
#include "evlist.h"
#include "parse-options.h"
#include "perf-args.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char stat_usage[] =
  "perf stat [<options>] [<command>]";

static const struct option_s stat_options[] =
{
  OPT_STRING('a', "all-cpus", "system-wide collection from all CPUs"),
  OPT_STRING('C', "cpu <cpu>", "list of cpus to monitor in system-wide"),
  OPT_STRING('e', "event <event>",
             "event selector. use 'perf list' to list available events"),
  OPT_STRING('p', "pid <pid>", "stat events on existing process id"),
};

static const uint64_t g_perf_default_config[PERF_COUNT_HW_MAX] =
{
  PERF_COUNT_HW_CPU_CYCLES,
  PERF_COUNT_HW_INSTRUCTIONS,
  PERF_COUNT_HW_CACHE_REFERENCES,
  PERF_COUNT_HW_CACHE_MISSES,
  PERF_COUNT_HW_BRANCH_INSTRUCTIONS,
  PERF_COUNT_HW_BRANCH_MISSES,
  PERF_COUNT_HW_BUS_CYCLES,
  PERF_COUNT_HW_STALLED_CYCLES_FRONTEND,
  PERF_COUNT_HW_STALLED_CYCLES_BACKEND,
  PERF_COUNT_HW_REF_CPU_CYCLES
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void stat_cmds_help(int sname)
{
  unsigned int i = 0;
  unsigned int longest = 0;

  printf("\n Usage: %s\n\n", stat_usage);

  for (i = 0; i < nitems(stat_options); i++)
    {
      if (longest < strlen(stat_options[i].long_name))
        {
          longest = strlen(stat_options[i].long_name);
        }
    }

  for (i = 0; i < nitems(stat_options); i++)
    {
      if (!sname || sname == stat_options[i].short_name)
        {
          printf("   -%c, --%-*s   %s\n", stat_options[i].short_name,
                                  longest, stat_options[i].long_name,
                                  stat_options[i].help);
        }
    }

  printf("\n");
}

static void print_counters(FAR struct evlist_s *evlist,
                           FAR struct timespec *ts)
{
  printf("\n Performance counter stats\n\n");

  evlist_print_counters(evlist);

  printf("\n %lld.%09ld seconds time elapsed\n",
         (long long)ts->tv_sec, ts->tv_nsec);
}

int perf_stat_handle(FAR struct evlist_s *evlist,
                     FAR struct stat_args_s *stat_args)
{
  int status = 0;
  pid_t child_pid;

  evlist_for_each_evsel(evlist, node, evsel_count_start, status);

  if (stat_args->cmd)
    {
      status = posix_spawn(&child_pid, stat_args->cmd,
                            NULL, NULL,
                            stat_args->cmd_args, NULL);
      if (status < 0)
        {
          fprintf(stderr, "cannot create process\n");
          return status;
        }

      if (waitpid(child_pid, &status, 0) < 0)
        {
          fprintf(stderr, "waitpid error\n");
          return status;
        }
    }
  else if (stat_args->sec > 0)
    {
      sleep(stat_args->sec);
    }

  evlist_for_each_evsel(evlist, node, evsel_read_counter, status);

  evlist_for_each_evsel(evlist, node, evsel_count_end, status);

  return status;
}

static int run_perf_stat(FAR struct evlist_s *evlist,
                         FAR struct stat_args_s *stat_args)
{
  int status = 0;
  struct timespec start_time;
  struct timespec end_time;
  struct timespec run_time;

  evlist->cpu = stat_args->cpu;
  evlist->pid = stat_args->pid;
  evlist->sec = stat_args->sec;
  evlist->type = stat_args->type;

  /* Counting a spawned workload: defer enable to the workload via
   * enable_on_exec so the perf tool process is not counted.  Monitoring an
   * existing pid or system-wide collection enables immediately as before.
   */

  evlist->enable_on_exec = (stat_args->cmd != NULL);

  if (stat_args->pid == -1 && stat_args->cpu == -1)
    {
      evlist->system_wide = true;
    }
  else
    {
      evlist->system_wide = false;
    }

  if (stat_args->events)
    {
      status = evlist_set_attrs_by_str(evlist, stat_args->events);
      if (status)
        {
          stat_cmds_help(0);
          return status;
        }
    }
  else
    {
      status = evlist_set_attrs(evlist, PERF_TYPE_HARDWARE,
                                g_perf_default_config,
                                nitems(g_perf_default_config));
      if (status)
        {
          return status;
        }
    }

  clock_gettime(CLOCK_MONOTONIC, &start_time);

  status = perf_stat_handle(evlist, stat_args);
  if (status)
    {
      return status;
    }

  clock_gettime(CLOCK_MONOTONIC, &end_time);

  clock_timespec_subtract(&end_time, &start_time, &run_time);

  print_counters(evlist, &run_time);

  return status;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int cmd_stat(int argc, FAR const char **argv)
{
  FAR struct evlist_s *evlist;
  int status = 0;
  struct stat_args_s stat_args;

  memset(&stat_args, 0, sizeof(struct stat_args_s));

  if (perf_parse_option(argc, (char **)argv, &stat_args) < 0)
    {
      stat_cmds_help(0);
      return -EINVAL;
    }

  evlist = evlist_new();
  if (evlist == NULL)
    {
      return -ENOMEM;
    }

  status = run_perf_stat(evlist, &stat_args);

  evlist_delete(evlist);

  return status;
}
