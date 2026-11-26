/****************************************************************************
 * apps/system/perf-tools/builtin/perf-args.c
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

#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "perf-args.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Parse a non-negative decimal argument.  The value is returned through
 * "value" so that the return code can report a malformed argument, which a
 * returned value cannot express.
 */

static int check_and_atoi(FAR const char *arg, FAR int *value)
{
  int i;

  if (arg[0] == '\0')
    {
      return -EINVAL;
    }

  for (i = 0; arg[i] != '\0'; i++)
    {
      if (!isdigit(arg[i]))
        {
          return -EINVAL;
        }
    }

  *value = atoi(arg);

  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int perf_parse_option(int argc, FAR char **argv,
                      FAR struct stat_args_s *stat_args)
{
  int opt;
  int ret;
  int value;

  memset(stat_args, 0, sizeof(struct stat_args_s));
  stat_args->pid = getpid();
  stat_args->cpu = -1;
  stat_args->cmd_nr = argc - 1;

  if (argc < 2)
    {
      return -EINVAL;
    }

  while ((opt = getopt(argc, argv, ":aC:p:e:c:m:o:g")) != -1)
    {
      switch (opt)
        {
          case 'a':
            if (stat_args->type & STAT_ARGS_CPU)
              {
                printf("Cannot use --all and --cpu together.\n");
                return -EINVAL;
              }

            stat_args->type |= STAT_ARGS_ALL;
            stat_args->cpu = -1;
            stat_args->cmd_nr -= 1;
            break;
          case 'C':
            if (stat_args->type & STAT_ARGS_ALL)
              {
                printf("Cannot use --all and --cpu together.\n");
                return -EINVAL;
              }

            stat_args->type |= STAT_ARGS_CPU;
            ret = check_and_atoi(optarg, &stat_args->cpu);
            if (ret < 0)
              {
                printf("Invalid cpu: %s\n", optarg);
                return ret;
              }

            if (stat_args->cpu >= CONFIG_SMP_NCPUS)
              {
                printf("Perf can support %d CPUs.\n", CONFIG_SMP_NCPUS);
                return -EINVAL;
              }

            stat_args->cmd_nr -= 2;
            break;
          case 'p':
            stat_args->type |= STAT_ARGS_TASK;
            ret = check_and_atoi(optarg, &stat_args->pid);
            if (ret < 0)
              {
                printf("Invalid pid: %s\n", optarg);
                return ret;
              }

            stat_args->cmd_nr -= 2;
            break;
          case 'e':
            stat_args->type |= STAT_ARGS_EVENT;
            stat_args->events = optarg;
            stat_args->cmd_nr -= 2;
            break;
          case 'h':
            return -EINVAL;
          case 'c':
            ret = check_and_atoi(optarg, &value);
            if (ret < 0)
              {
                printf("Invalid count: %s\n", optarg);
                return ret;
              }

            stat_args->sample_period = value;
            stat_args->cmd_nr -= 2;
            break;
          case 'm':
            ret = check_and_atoi(optarg, &value);
            if (ret < 0)
              {
                printf("Invalid mmap size: %s\n", optarg);
                return ret;
              }

            stat_args->buffer_size = value;
            stat_args->cmd_nr -= 2;
            break;
          case 'o':
            stat_args->out_file = optarg;
            stat_args->cmd_nr -= 2;
            break;
          case 'g':
            stat_args->call_chain = true;
            stat_args->cmd_nr -= 1;
            break;
          default:
            return -EINVAL;
        }
    }

  /* System-wide collection (-a or -C) binds events to CPUs instead of a
   * task: there is no target pid, so force pid -1 and skip the pid check.
   */

  if (stat_args->type & (STAT_ARGS_ALL | STAT_ARGS_CPU))
    {
      stat_args->pid = -1;
    }

  if (stat_args->pid != -1)
    {
      ret = kill(stat_args->pid, 0);
      if (ret == -1 && errno == ESRCH)
        {
          printf("The specified process does not exist\n");
          return -EINVAL;
        }
      else if (ret != 0)
        {
          printf("Error trying to determine the process\n");
          return -EINVAL;
        }
    }

  stat_args->sec = 0;

  if (stat_args->cmd_nr <= 0)
    {
      /* Every mode needs a trailing workload, including a system-wide one:
       * it is what bounds the capture.  "perf record -a -e cycles sleep 5"
       * samples all CPUs for as long as the sleep runs.
       */

      printf("No command specified to record.\n");
      return -EINVAL;
    }

  stat_args->cmd = argv[optind];
  stat_args->cmd_args = &argv[optind];

  if (!stat_args->cmd)
    {
      return -EINVAL;
    }

  if (!strcmp(stat_args->cmd, "sleep"))
    {
      /* Perf test detects a specific thread at a specified time. */

      if (stat_args->cmd_nr != 2)
        {
          return -EINVAL;
        }

      printf("Sleep command detected. Setting duration for recording.\n");
      ret = check_and_atoi(stat_args->cmd_args[1], &stat_args->sec);
      if (ret < 0)
        {
          return ret;
        }

      if (stat_args->sec <= 0)
        {
          return -EINVAL;
        }

      stat_args->cmd = NULL;
      stat_args->cmd_args = NULL;
      stat_args->cmd_nr = 0;
    }
  else if (stat_args->type & STAT_ARGS_TASK)
    {
      /* When monitoring a specific task, clear cmd to avoid
       * launching a new process.
       */

      printf("Monitoring existing process %d.\n", stat_args->pid);
      stat_args->cmd = NULL;
      stat_args->cmd_args = NULL;
      stat_args->cmd_nr = 0;
    }
  else
    {
      /* If no command is specified,
       * set to monitor the cmd pointing to the app
       */

      printf("No command specified. Monitoring new process.\n");
      stat_args->type |= STAT_ARGS_FORK;
    }

  return 0;
}
