/****************************************************************************
 * apps/examples/ocu/ocu_main.c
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

#include <sys/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <inttypes.h>

#include <nuttx/timers/ocu.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifndef CONFIG_EXAMPLES_OCU_DEVPATH
#  define CONFIG_EXAMPLES_OCU_DEVPATH "/dev/ocu0"
#endif

#ifndef CONFIG_EXAMPLES_OCU_THRESHOLD
#  define CONFIG_EXAMPLES_OCU_THRESHOLD 24000
#endif

#ifndef CONFIG_EXAMPLES_OCU_NMATCHES
#  define CONFIG_EXAMPLES_OCU_NMATCHES 5
#endif

/* Signal used for compare-match notification */

#define OCU_SIGNO 17

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct ocu_args_s
{
  FAR const char *devpath;   /* -p <path>   */
  bool            pinmode;   /* -P          */
  uint32_t        threshold; /* -t <ticks>  */
  int             nmatches;  /* -n <count>  */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void ocu_help(void)
{
  printf("Usage: ocu [-p devpath] [-P] [-n matches] [-t ticks]\n"
         "  -p <devpath>  OCU device (default %s)\n"
         "  -P            pin-drive mode: force the output pin"
         " HIGH/LOW/HIGH/LOW\n"
         "  -n <matches>  compare-match mode: count this many matches"
         " (default %d)\n"
         "  -t <ticks>    compare threshold in counter ticks (default %d)\n",
         CONFIG_EXAMPLES_OCU_DEVPATH, CONFIG_EXAMPLES_OCU_NMATCHES,
         CONFIG_EXAMPLES_OCU_THRESHOLD);
}

static void ocu_parse_args(int argc, FAR char *argv[],
                           FAR struct ocu_args_s *args)
{
  int i;

  args->devpath   = CONFIG_EXAMPLES_OCU_DEVPATH;
  args->pinmode   = false;
  args->threshold = CONFIG_EXAMPLES_OCU_THRESHOLD;
  args->nmatches  = CONFIG_EXAMPLES_OCU_NMATCHES;

  for (i = 1; i < argc; i++)
    {
      if (strcmp(argv[i], "-p") == 0 && i + 1 < argc)
        {
          args->devpath = argv[++i];
        }
      else if (strcmp(argv[i], "-P") == 0)
        {
          args->pinmode = true;
        }
      else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc)
        {
          args->nmatches = atoi(argv[++i]);
        }
      else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc)
        {
          args->threshold = (uint32_t)strtoul(argv[++i], NULL, 0);
        }
      else
        {
          ocu_help();
          exit(EXIT_FAILURE);
        }
    }
}

/****************************************************************************
 * Name: ocu_report_status
 *
 * Description:
 *   Read and print the channel status.
 *
 ****************************************************************************/

static int ocu_report_status(int fd)
{
  struct ocu_status_s status;
  int ret;

  ret = ioctl(fd, OCUIOC_GETSTATUS, (unsigned long)((uintptr_t)&status));
  if (ret < 0)
    {
      printf("ocu_main: OCUIOC_GETSTATUS failed: %d\n", errno);
      return ret;
    }

  printf("ocu_main: status: flags=0x%08" PRIx32 " active=%d notify=%d "
         "pin=%d\n", status.flags,
         (status.flags & OCUFLAGS_ACTIVE)   ? 1 : 0,
         (status.flags & OCUFLAGS_NOTIF_EN) ? 1 : 0,
         (status.flags & OCUFLAGS_PIN_AVAIL) ? 1 : 0);
  return OK;
}

static int ocu_report_counter(int fd)
{
  uint32_t counter = 0;
  int ret;

  ret = ioctl(fd, OCUIOC_GETCOUNTER, (unsigned long)((uintptr_t)&counter));
  if (ret < 0)
    {
      printf("ocu_main: OCUIOC_GETCOUNTER failed: %d\n", errno);
      return ret;
    }

  printf("ocu_main: counter: %" PRIu32 "\n", counter);
  return OK;
}

/****************************************************************************
 * Name: ocu_run_pinmode
 *
 * Description:
 *   Force the output pin through a HIGH/LOW/HIGH/LOW walk with
 *   OCUIOC_SETPINSTATE.  The channel must stay STOPPED for direct pin
 *   control.  Prints one status + counter reading and the transition count.
 *
 ****************************************************************************/

static int ocu_run_pinmode(int fd)
{
  static const enum ocu_pinstate_e walk[] =
    {
      OCU_PINSTATE_HIGH,
      OCU_PINSTATE_LOW,
      OCU_PINSTATE_HIGH,
      OCU_PINSTATE_LOW,
    };

  int transitions = 0;
  int ret;
  size_t i;

  /* Report status (pin availability) and a live counter reading. */

  ocu_report_status(fd);
  ocu_report_counter(fd);

  for (i = 0; i < sizeof(walk) / sizeof(walk[0]); i++)
    {
      ret = ioctl(fd, OCUIOC_SETPINSTATE, (unsigned long)walk[i]);
      if (ret < 0)
        {
          printf("ocu_main: OCUIOC_SETPINSTATE(%d) failed: %d\n",
                 (int)walk[i], errno);
          return ret;
        }

      transitions++;
      usleep(100 * 1000);
    }

  /* Show the counter kept running while we toggled the pin. */

  ocu_report_counter(fd);

  printf("ocu_main: pin transitions: %d\n", transitions);
  return OK;
}

/****************************************************************************
 * Name: ocu_run_matchmode
 *
 * Description:
 *   Arm a relative compare threshold, enable notification, START the
 *   channel and count @nmatches compare-match signals, re-arming after
 *   each.  The default pin action (toggle) moves the output pin on every
 *   match.  Prints the match count and how far the counter advanced.
 *
 ****************************************************************************/

static int ocu_run_matchmode(int fd, uint32_t threshold, int nmatches)
{
  struct ocu_rel_threshold_s rel;
  struct ocu_notify_s notify;
  uint32_t start_counter = 0;
  uint32_t end_counter = 0;
  sigset_t oldset;
  sigset_t set;
  int matches = 0;
  int ret;

  /* Block the notification signal so sigtimedwait() can collect it. */

  sigemptyset(&set);
  sigaddset(&set, OCU_SIGNO);
  sigprocmask(SIG_BLOCK, &set, &oldset);

  /* Register for compare-match notification via signal. */

  memset(&notify, 0, sizeof(notify));
  notify.enable          = true;
  notify.pid             = getpid();
  notify.event.sigev_notify = SIGEV_SIGNAL;
  notify.event.sigev_signo  = OCU_SIGNO;

  ret = ioctl(fd, OCUIOC_NOTIFICATION, (unsigned long)((uintptr_t)&notify));
  if (ret < 0)
    {
      printf("ocu_main: OCUIOC_NOTIFICATION failed: %d\n", errno);
      goto errout_with_sigmask;
    }

  /* Arm the first compare threshold relative to the current counter. */

  memset(&rel, 0, sizeof(rel));
  rel.relative = threshold;
  ret = ioctl(fd, OCUIOC_SETRELTHRESHOLD,
              (unsigned long)((uintptr_t)&rel));
  if (ret < 0)
    {
      printf("ocu_main: OCUIOC_SETRELTHRESHOLD failed: %d\n", errno);
      goto errout_with_notify;
    }

  ioctl(fd, OCUIOC_GETCOUNTER,
        (unsigned long)((uintptr_t)&start_counter));

  ret = ioctl(fd, OCUIOC_START, 0);
  if (ret < 0)
    {
      printf("ocu_main: OCUIOC_START failed: %d\n", errno);
      goto errout_with_notify;
    }

  while (matches < nmatches)
    {
      struct timespec timeout;

      timeout.tv_sec  = 5;
      timeout.tv_nsec = 0;

      ret = sigtimedwait(&set, NULL, &timeout);
      if (ret < 0)
        {
          printf("ocu_main: timed out waiting for match %d: %d\n",
                 matches + 1, errno);
          break;
        }

      matches++;

      /* Re-arm the next compare relative to the current counter. */

      memset(&rel, 0, sizeof(rel));
      rel.relative = threshold;
      ioctl(fd, OCUIOC_SETRELTHRESHOLD,
            (unsigned long)((uintptr_t)&rel));
    }

  ioctl(fd, OCUIOC_GETCOUNTER, (unsigned long)((uintptr_t)&end_counter));
  ioctl(fd, OCUIOC_STOP, 0);

  printf("ocu_main: matches: %d\n", matches);
  printf("ocu_main: counter advanced: %" PRIu32 " ticks\n",
         end_counter - start_counter);
  ret = matches == nmatches ? OK : -ETIMEDOUT;

errout_with_notify:
  memset(&notify, 0, sizeof(notify));
  notify.enable = false;
  notify.pid    = getpid();
  ioctl(fd, OCUIOC_NOTIFICATION, (unsigned long)((uintptr_t)&notify));

errout_with_sigmask:
  sigprocmask(SIG_SETMASK, &oldset, NULL);
  return ret;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct ocu_args_s args;
  int fd;
  int ret;

  ocu_parse_args(argc, argv, &args);

  fd = open(args.devpath, O_RDONLY);
  if (fd < 0)
    {
      printf("ocu_main: failed to open %s: %d\n", args.devpath, errno);
      return EXIT_FAILURE;
    }

  if (args.pinmode)
    {
      ret = ocu_run_pinmode(fd);
    }
  else
    {
      ret = ocu_run_matchmode(fd, args.threshold, args.nmatches);
    }

  close(fd);

  if (ret < 0)
    {
      printf("ocu_main: failed: %d\n", ret);
      return EXIT_FAILURE;
    }

  printf("ocu_main: done\n");
  return EXIT_SUCCESS;
}
