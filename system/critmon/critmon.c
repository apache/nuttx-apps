/****************************************************************************
 * apps/system/critmon/critmon.c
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

#include <sys/types.h>
#include <stdbool.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <fcntl.h>
#include <dirent.h>
#include <sched.h>
#include <syslog.h>
#include <errno.h>

#ifdef CONFIG_SYSTEM_CRITMONITOR

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifndef CONFIG_SYSTEM_CRITMONITOR_DAEMON_STACKSIZE
#  define CONFIG_SYSTEM_CRITMONITOR_DAEMON_STACKSIZE 2048
#endif

#ifndef CONFIG_SYSTEM_CRITMONITOR_DAEMON_PRIORITY
#  define CONFIG_SYSTEM_CRITMONITOR_DAEMON_PRIORITY 50
#endif

#ifndef CONFIG_SYSTEM_CRITMONITOR_INTERVAL
#  define CONFIG_SYSTEM_CRITMONITOR_INTERVAL 2
#endif

#ifndef CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT
#  define CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT "/proc"
#endif

#define STATE_LINELEN 128

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct critmon_state_s
{
  volatile bool started;
  volatile bool stop;
  pid_t pid;
  char line[STATE_LINELEN];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct critmon_state_s g_critmon;

#if CONFIG_TASK_NAME_SIZE > 0
static const char g_name[] = "Name:";
#endif

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: critmon_isolate_value
 ****************************************************************************/

static FAR char *critmon_isolate_value(FAR char *line)
{
  FAR char *ptr;

  while (isblank(*line) && *line != '\0')
    {
      line++;
    }

  ptr = line;
  while (*ptr != '\n' && *ptr != '\r' && *ptr != '\0')
    {
      ptr++;
    }

  *ptr = '\0';
  return line;
}

/****************************************************************************
 * Name: critmon_process_directory
 ****************************************************************************/

static int critmon_process_directory(FAR struct dirent *entryp)
{
  FAR const char *tmpstr;
  FAR char *filepath;
  FAR char *maxpreemp;
  FAR char *maxirqdis;
  FAR char *maxbusywait;
  FAR char *allbusywait;
  FAR char *maxrun;
  FAR char *runtime;
  FAR char *pos;
  FILE *stream;
  int len;
  int ret;

#if CONFIG_TASK_NAME_SIZE > 0
  FAR char *name = NULL;

  /* Read the task status to get the task name */

  filepath = NULL;
  ret = asprintf(&filepath,
                 CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT "/%s/status",
                 entryp->d_name);
  if (ret < 0)
    {
      fprintf(stderr,
              "Csection Monitor: Failed to create path to status file\n");
      return -ENOMEM;
    }

  /* Open the status file */

  stream = fopen(filepath, "r");
  if (stream == NULL)
    {
      ret = -errno;
      fprintf(stderr, "Csection Monitor: Failed to open %s: %d\n",
              filepath, ret);
      goto errout_with_filepath;
    }

  while (fgets(g_critmon.line, STATE_LINELEN, stream) != NULL)
    {
      g_critmon.line[STATE_LINELEN - 1] = '\n';
      len = strlen(g_name);
      if (strncmp(g_critmon.line, g_name, len) == 0)
        {
          tmpstr = critmon_isolate_value(&g_critmon.line[len]);
          if (*tmpstr == '\0')
            {
              ret = -EINVAL;
              goto errout_with_stream;
            }

          name = strdup(tmpstr);
          if (name == NULL)
            {
              ret = -EINVAL;
              goto errout_with_stream;
            }
        }
    }

  free(filepath);
  fclose(stream);
#endif

  /* Read critical section information */

  filepath = NULL;

  ret = asprintf(&filepath,
                 CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT "/%s/critmon",
                 entryp->d_name);
  if (ret < 0)
    {
      fprintf(stderr, "Csection Monitor: "
              "Failed to create path to Csection file\n");
      ret = -EINVAL;
      goto errout_with_name;
    }

  /* Open the Csection file */

  stream = fopen(filepath, "r");
  if (stream == NULL)
    {
      ret = -errno;
      fprintf(stderr, "Csection Monitor: Failed to open %s: %d\n",
              filepath, ret);
      goto errout_with_filepath;
    }

  /* Read the line containing the Csection max durations */

  if (fgets(g_critmon.line, STATE_LINELEN, stream) == NULL)
    {
      ret = -errno;
      fprintf(stderr, "Csection Monitor: Failed to read from %s: %d\n",
              filepath, ret);
      goto errout_with_stream;
    }

  /* Input Format:   X.XXXXXXXXX,X.XXXXXXXXX,X.XXXXXXXXX
   * Output Format:  X.XXXXXXXXX X.XXXXXXXXX X.XXXXXXXXX NNNNN <name>
   */

  pos = critmon_isolate_value(g_critmon.line);

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_PREEMPTION >= 0
  maxpreemp = pos;
  pos = strchrnul(pos, ',');
  if (*pos != '\0')
    {
      *pos++ = '\0';
    }
#else
  maxpreemp = "None";
#endif

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_IRQDISABLE >= 0
  maxirqdis = pos;
  pos = strchrnul(pos, ',');
  if (*pos != '\0')
    {
      *pos++ = '\0';
    }
#else
  maxirqdis = "None";
#endif

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_BUSYWAIT >= 0
  maxbusywait = pos;
  pos = strchr(pos, ',');
  if (pos != NULL)
    {
      *pos++  = '\0';
    }

  allbusywait = pos;
  pos = strchr(pos, ',');
  if (pos != NULL)
    {
      *pos++  = '\0';
    }
#else
  maxbusywait = "None";
  allbusywait = "None";
#endif

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_THREAD >= 0
  maxrun = pos;
  pos = strchrnul(pos, ',');
  if (*pos != '\0')
    {
      *pos++ = '\0';
    }

  runtime = pos;
  pos = strchrnul(pos, ',');
  if (*pos != '\0')
    {
      *pos++ = '\0';
    }
#else
  maxrun  = "None";
  runtime = "None";
#endif

  /* Finally, output the stack info that we gleaned from the procfs */

#if CONFIG_TASK_NAME_SIZE > 0
  printf("%-29s %-29s %-29s %-29s %-16s %-16s %-5s %s\n",
         maxpreemp, maxirqdis, maxbusywait, allbusywait,
         maxrun, runtime, entryp->d_name, name);
#else
  printf("%-29s %-29s %-29s %-29s %16s %16s %5s\n",
         maxpreemp, maxirqdis, maxbusywait, allbusywait,
         maxrun, runtime, entryp->d_name);
#endif

  ret = OK;

errout_with_stream:
  fclose(stream);

errout_with_filepath:
  free(filepath);

errout_with_name:
#if CONFIG_TASK_NAME_SIZE > 0
  if (name != NULL)
    {
      free(name);
    }
#endif

  return ret;
}

/****************************************************************************
 * Name: critmon_check_name
 ****************************************************************************/

static bool critmon_check_name(FAR char *name)
{
  int i;

  /* Check each character in the name */

  for (i = 0; i < NAME_MAX && name[i] != '\0'; i++)
    {
      if (!isdigit(name[i]))
        {
          /* Name contains something other than a decimal numeric character */

          return false;
        }
    }

  return true;
}

/****************************************************************************
 * Name: critmon_global_crit
 ****************************************************************************/

static void critmon_global_crit(void)
{
  FAR char *filepath;
  FAR char *cpu;
  FAR char *maxpreemp;
  FAR char *maxirqdis;
  FAR char *maxbusywait;
  FAR char *allbusywait;
  FAR char *pos;
  FILE *stream;
  int errcode;
  int ret;

  /* Read critical section information */

  filepath = NULL;

  ret = asprintf(&filepath,
                 CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT "/critmon");
  if (ret < 0)
    {
      fprintf(stderr, "Csection Monitor: "
              "Failed to create path to Csection file\n");
      return;
    }

  /* Open the Csection file */

  stream = fopen(filepath, "r");
  if (stream == NULL)
    {
      errcode = errno;
      fprintf(stderr, "Csection Monitor: Failed to open %s: %d\n",
              filepath, errcode);
      goto errout_with_filepath;
    }

  /* Read the line containing the Csection max durations for each CPU */

  while (fgets(g_critmon.line, STATE_LINELEN, stream) != NULL)
    {
      /* Input Format:  X,X.XXXXXXXXX,X.XXXXXXXXX
       * Output Format: X.XXXXXXXXX X.XXXXXXXXX       CPU X
       */

      pos = critmon_isolate_value(g_critmon.line);
      cpu = pos;
      pos = strchrnul(pos, ',');
      if (*pos != '\0')
        {
          *pos++ = '\0';
        }

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_PREEMPTION >= 0
      maxpreemp = pos;
      pos = strchrnul(pos, ',');
      if (*pos != '\0')
        {
          *pos++ = '\0';
        }
#else
      maxpreemp = "None";
#endif

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_IRQDISABLE >= 0
      maxirqdis = pos;
      pos = strchrnul(pos, ',');
      if (*pos != '\0')
        {
          *pos++ = '\0';
        }
#else
      maxirqdis = "None";
#endif

#if CONFIG_SCHED_CRITMONITOR_MAXTIME_BUSYWAIT >= 0
      maxbusywait = pos;
      pos = strchr(pos, ',');
      if (pos != NULL)
        {
          *pos++  = '\0';
        }

      allbusywait = pos;
      pos = strchr(pos, ',');
      if (pos != NULL)
        {
          *pos++  = '\0';
        }
#else
      maxbusywait = "None";
      allbusywait = "None";
#endif

      /* Finally, output the stack info that we gleaned from the procfs */

      printf("%-29s %-29s %-29s %-29s ---------------- ---------------- ----"
             "  CPU %s\n",
              maxpreemp, maxirqdis, maxbusywait, allbusywait, cpu);
    }

  fclose(stream);

errout_with_filepath:
  free(filepath);
}

/****************************************************************************
 * Name: critmon_list_once
 ****************************************************************************/

static int critmon_list_once(void)
{
  int exitcode = EXIT_SUCCESS;
  int errcount = 0;
  DIR *dirp;
  int ret;

  /* Output a Header */

#if CONFIG_TASK_NAME_SIZE > 0
  printf("PRE-EMPTION CALLER            IRQ-DISABLE CALLER            "
         "BUSYWAIT-MAX CALLER           BUSYWAIT-ALL RATE (%%)         "
         "RUN              TIME             PID   DESCRIPTION\n");
#else
  printf("PRE-EMPTION CALLER            IRQ-DISABLE  CALLER            "
         "BUSYWAIT-MAX CALLER           BUSYWAIT-ALL RATE (%%)         "
         "RUN              TIME             PID\n");
#endif

  /* Should global usage first */

  critmon_global_crit();

  /* Open the top-level procfs directory */

  dirp = opendir(CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT);
  if (dirp == NULL)
    {
      /* Failed to open the directory */

      fprintf(stderr, "Csection Monitor: Failed to open directory: %s\n",
              CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT);
      return EXIT_FAILURE;
    }

  /* Read each directory entry */

  for (; ; )
    {
      FAR struct dirent *entryp = readdir(dirp);

      if (entryp == NULL)
        {
          /* Finished with this directory */

          break;
        }

      /* Task/thread entries in the /proc directory will all be (1)
       * directories with (2) all numeric names.
       */

      if (DIRENT_ISDIRECTORY(entryp->d_type) &&
          critmon_check_name(entryp->d_name))
        {
          /* Looks good -- process the directory */

          ret = critmon_process_directory(entryp);
          if (ret < 0)
            {
              /* Failed to process the thread directory */

              fprintf(stderr, "Csection Monitor: "
                      "Failed to process sub-directory: %s\n",
                      entryp->d_name);

              if (++errcount > 100)
                {
                  fprintf(stderr, "Csection Monitor: "
                          "Too many errors ... exiting\n");
                  exitcode = EXIT_FAILURE;
                  break;
                }
            }
        }
    }

  closedir(dirp);
  fputc('\n', stdout);
  return exitcode;
}

/****************************************************************************
 * Name: critmon_daemon
 ****************************************************************************/

static int critmon_daemon(int argc, char **argv)
{
  int exitcode = EXIT_SUCCESS;

  printf("Csection Monitor: Running: %d\n", g_critmon.pid);

  /* Loop until we detect that there is a request to stop. */

  while (!g_critmon.stop)
    {
      exitcode = critmon_list_once();
      if (exitcode != EXIT_SUCCESS)
        {
          break;
        }

      /* Wait for the next sample interval */

      sleep(CONFIG_SYSTEM_CRITMONITOR_INTERVAL);
    }

  /* Stopped */

  g_critmon.stop    = false;
  g_critmon.started = false;
  printf("Csection Monitor: Stopped: %d\n", g_critmon.pid);

  return exitcode;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int critmon_start_main(int argc, char **argv)
{
  /* Has the monitor already started? */

  sched_lock();
  if (!g_critmon.started)
    {
      int ret;

      /* No.. start it now */

      /* Then start the stack monitoring daemon */

      g_critmon.started = true;
      g_critmon.stop    = false;

      ret = task_create("Csection Monitor",
                        CONFIG_SYSTEM_CRITMONITOR_DAEMON_PRIORITY,
                        CONFIG_SYSTEM_CRITMONITOR_DAEMON_STACKSIZE,
                        critmon_daemon, NULL);
      if (ret < 0)
        {
          int errcode = errno;

          printf("Csection Monitor ERROR: "
                 "Failed to start the stack monitor: %d\n",
                 errcode);
        }
      else
        {
          g_critmon.pid = ret;
          printf("Csection Monitor: Started: %d\n", g_critmon.pid);
        }

      sched_unlock();
      return 0;
    }

  sched_unlock();
  printf("Csection Monitor: %s: %d\n",
         g_critmon.stop ? "Stopping" : "Running", g_critmon.pid);
  return 0;
}

int critmon_stop_main(int argc, char **argv)
{
  /* Has the monitor already started? */

  if (g_critmon.started)
    {
      /* Stop the stack monitor.  The next time the monitor wakes up,
       * it will see the stop indication and will exist.
       */

      printf("Csection Monitor: Stopping: %d\n", g_critmon.pid);
      g_critmon.stop = true;
    }

  printf("Csection Monitor: Stopped: %d\n", g_critmon.pid);
  return 0;
}

int critmon_main(int argc, char **argv)
{
  /* No argument: dump the current critical-section statistics once. */

  if (argc < 2)
    {
      return critmon_list_once();
    }

  /* "on"/"off", optionally followed by a monitor type name (thread,
   * wqueue, preemption, irqdisable, busywait, irq, wdog), toggles the
   * runtime monitor gates through the procfs write interface, the
   * same channel irqinfo uses.  Without a type name every linked
   * monitor is toggled.
   */

  if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0)
    {
      char buf[24];
      int fd;
      int len;
      int ret;

      if (argc >= 3)
        {
          len = snprintf(buf, sizeof(buf), "%s %s", argv[1], argv[2]);
        }
      else
        {
          len = snprintf(buf, sizeof(buf), "%s", argv[1]);
        }

      if (len < 0 || len >= (int)sizeof(buf))
        {
          fprintf(stderr, "ERROR: type name too long\n");
          return EXIT_FAILURE;
        }

      fd = open(CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT "/critmon",
                O_WRONLY);
      if (fd < 0)
        {
          fprintf(stderr, "ERROR: failed to open %s/critmon: %d\n",
                  CONFIG_SYSTEM_CRITMONITOR_MOUNTPOINT, errno);
          return EXIT_FAILURE;
        }

      ret = write(fd, buf, len);
      if (ret < 0)
        {
          int errcode = errno;

          close(fd);
          fprintf(stderr, "ERROR: write failed: %d\n", errcode);
          return EXIT_FAILURE;
        }
      else if (ret != len)
        {
          close(fd);
          fprintf(stderr, "ERROR: write partial: %d\n", ret);
          return EXIT_FAILURE;
        }

      close(fd);
      return EXIT_SUCCESS;
    }

  fprintf(stderr, "Usage: critmon [on|off [type]]\n");
  return EXIT_FAILURE;
}

#endif /* CONFIG_SYSTEM_CRITMONITOR */