/****************************************************************************
 * apps/system/trace/trace.c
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/ioctl.h>

#include <nuttx/sched_note.h>
#include <nuttx/note/note_driver.h>

#include "trace.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: note_enable
 ****************************************************************************/

static bool note_enable(int notefd, int enable)
{
  struct note_filter_mode_s mode;

  ioctl(notefd, NOTE_GETFILTER, (unsigned long)&mode);

  if (NOTE_FILTER_TYPEMASK_ISSET(NOTE_ALL, &mode) != enable)
    {
      /* No change */

      return false;
    }

  if (enable)
    {
      NOTE_FILTER_TYPEMASK_CLR(NOTE_ALL, &mode);
    }
  else
    {
      NOTE_FILTER_TYPEMASK_SET(NOTE_ALL, &mode);
    }

  ioctl(notefd, NOTE_SETFILTER, (unsigned long)&mode);
  return true;
}

/****************************************************************************
 * Name: trace_cmd_start
 ****************************************************************************/

static int trace_cmd_start(int notefd, int index, int argc, FAR char **argv)
{
  FAR char *endptr;
  int duration = 0;
  bool cont = false;

  /* Usage: trace start [-c][<duration>] */

  if (index < argc)
    {
      if (strcmp(argv[index], "-c") == 0)
        {
          cont = true;
          index++;
        }
    }

  if (index < argc)
    {
      duration = strtoul(argv[index], &endptr, 0);
      if (!duration || endptr == argv[index] || *endptr != '\0')
        {
          fprintf(stderr,
                  "trace start: invalid argument '%s'\n", argv[index]);
          return ERROR;
        }

      index++;
    }

  /* Clear the trace buffer */

  if (!cont)
    {
      trace_dump_clear(notefd);
    }

  /* Start tracing */

  note_enable(notefd, true);

  if (duration > 0)
    {
      /* If <duration> is given, stop tracing after specified seconds. */

      sleep(duration);
      note_enable(notefd, false);
    }

  return index;
}

/****************************************************************************
 * Name: trace_cmd_dump
 ****************************************************************************/

#ifdef CONFIG_DRIVERS_NOTERAM
static int trace_cmd_dump(int notefd, int index, int argc,
                          FAR char **argv)
{
  FAR FILE *out = stdout;
  bool changed = false;
  bool binary = false;
  bool cont = false;
  int ret;

  /* Usage: trace dump [-b][-c][<filename>] */

  if (index < argc)
    {
      if (strcmp(argv[index], "-b") == 0)
        {
          binary = true;
          index++;
        }
    }

  if (index < argc)
    {
      if (strcmp(argv[index], "-c") == 0)
        {
          cont = true;
          index++;
        }
    }

  /* If <filename> is '-' or not given, trace dump is displayed
   * to stdout.
   */

  if (index < argc)
    {
      if (strcmp(argv[index], "-") != 0)
        {
          /* If <filename> is given, open the file stream for output. */

          out = fopen(argv[index], "w");
          if (out == NULL)
            {
              fprintf(stderr,
                      "trace dump: cannot open '%s'\n", argv[index]);
              return ERROR;
            }
        }

      index++;
    }

  /* Stop the tracing before dump */

  if (!cont)
    {
      changed = note_enable(notefd, false);
    }

  /* Dump the trace header */

  if (!binary)
    {
      fputs("# tracer: nop\n#\n", out);
    }

  /* Dump the trace data */

  ret = trace_dump(notefd, out, binary);

  if (changed)
    {
      note_enable(notefd, true);
    }

  /* If needed, close the file stream for dump. */

  if (out != stdout)
    {
      fclose(out);
    }

  if (ret < 0)
    {
      fprintf(stderr,
              "trace dump: dump failed\n");
      return ERROR;
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_cmd
 ****************************************************************************/

#ifdef CONFIG_SYSTEM_SYSTEM
static int trace_cmd_cmd(int notefd, int index, int argc, FAR char **argv)
{
  char command[LINE_MAX];
  bool changed;
  bool cont = false;

  /* Usage: trace cmd [-c] <command> [<args>...] */

  if (index < argc)
    {
      if (strcmp(argv[index], "-c") == 0)
        {
          cont = true;
          index++;
        }
    }

  if (index >= argc)
    {
      /* <command> parameter is mandatory. */

      fprintf(stderr,
              "trace cmd: no argument\n");
      return ERROR;
    }

  command[0] = '\0';
  while (index < argc)
    {
      strlcat(command, argv[index], sizeof(command));
      strlcat(command, " ", sizeof(command));
      index++;
    }

  /* Clear the trace buffer */

  if (!cont)
    {
      trace_dump_clear(notefd);
    }

  /* Execute the command with tracing */

  changed = note_enable(notefd, true);

  system(command);

  if (changed)
    {
      note_enable(notefd, false);
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_mode
 ****************************************************************************/

static int trace_cmd_mode(int notefd, FAR const char *name, int index,
                          int argc, FAR char **argv)
{
  struct note_filter_mode_s mode;
  bool owmode;
  bool enable;
  bool modified = false;
#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
  struct note_filter_syscall_s filter_syscall;
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
  struct note_filter_irq_s filter_irq;
#endif

#if defined(CONFIG_SCHED_INSTRUMENTATION_SYSCALL) ||\
    defined(CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER)
  int i;
  int count;
#endif

  /* Usage: trace mode [{+|-}{o|s|a|i}...] */

  /* Get current trace mode */

  ioctl(notefd, NOTE_GETFILTER, (unsigned long)&mode);
  owmode = trace_dump_get_overwrite(notefd);

  /* Parse the mode setting parameters */

  while (index < argc)
    {
      if (argv[index][0] != '-' && argv[index][0] != '+')
        {
          break;
        }

      enable = (argv[index][0] == '+');

      switch (argv[index][1])
        {
#ifdef CONFIG_DRIVERS_NOTERAM
          case 'o':   /* Overwrite mode */
            owmode = enable;
            break;
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_SWITCH
          case 'w':   /* Switch trace */
            if (enable)
              {
                mode.type_mask &= ~NOTE_FILTER_MODE_FLAG_SWITCH;
              }
            else
              {
                mode.type_mask |= NOTE_FILTER_MODE_FLAG_SWITCH;
              }
            break;
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
          case 's':   /* Syscall trace */
            if (enable)
              {
                mode.type_mask &= ~NOTE_FILTER_MODE_FLAG_SYSCALL;
              }
            else
              {
                mode.type_mask |= NOTE_FILTER_MODE_FLAG_SYSCALL;
              }
            break;
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
          case 'i':   /* IRQ trace */
            if (enable)
              {
                mode.type_mask &= ~NOTE_FILTER_MODE_FLAG_IRQ;
              }
            else
              {
                mode.type_mask |= NOTE_FILTER_MODE_FLAG_IRQ;
              }
            break;
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_DUMP
          case 'd':   /* Dump trace */
            if (enable)
              {
                mode.type_mask &= ~NOTE_FILTER_MODE_FLAG_DUMP;
              }
            else
              {
                mode.type_mask |= NOTE_FILTER_MODE_FLAG_DUMP;
              }
            break;
#endif

          default:
            fprintf(stderr,
                    "trace mode: invalid option '%s'\n", argv[index]);
            return ERROR;
        }

      index++;
      modified = true;
    }

  if (modified)
    {
      /* Update trace mode */

      ioctl(notefd, NOTE_SETFILTER, (unsigned long)&mode);
      trace_dump_set_overwrite(notefd, owmode);

      return index;
    }

  /* If no parameter, display current trace mode setting. */

  printf("Task trace mode(/dev/note/%s):\n", name);
  printf(" Trace                   : %s\n",
         NOTE_FILTER_TYPEMASK_ISSET(NOTE_ALL, &mode) ?
         "disabled" : "enabled");
  printf(" Trace filter mode       : %016" PRIx64 "\n", mode.type_mask);

#ifdef CONFIG_DRIVERS_NOTERAM
  printf(" Overwrite               : %s\n",
         owmode ? "on  (+o)" : "off (-o)");
#endif

#ifdef CONFIG_SMP
  printf(" CPU trace mask          : %08" PRIx32 "\n", mode.cpuset);
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_SWITCH
  printf(" Switch trace            : %s\n",
         (mode.type_mask & NOTE_FILTER_MODE_FLAG_SWITCH) ?
         "off  (-w)" : "on (+w)");
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_DUMP
  printf(" Dump trace              : %s\n",
         (mode.type_mask & NOTE_FILTER_MODE_FLAG_DUMP) ?
         "off  (-d)" : "on (+d)");
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
  ioctl(notefd, NOTE_GETSYSCALLFILTER, (unsigned long)&filter_syscall);
  for (count = i = 0; i < SYS_nsyscalls; i++)
    {
      if (NOTE_FILTER_SYSCALLMASK_ISSET(i, &filter_syscall))
        {
          count++;
        }
    }

  printf(" Syscall trace           : %s\n",
         (mode.type_mask & NOTE_FILTER_MODE_FLAG_SYSCALL) ?
          "off  (-s)" : "on  (+s)");
  if ((mode.type_mask & NOTE_FILTER_MODE_FLAG_SYSCALL) == 0)
    {
      printf("  Filtered Syscalls      : %d\n", count);
    }
#endif

#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
  ioctl(notefd, NOTE_GETIRQFILTER, (unsigned long)&filter_irq);
  for (count = i = 0; i < NR_IRQS; i++)
    {
      if (NOTE_FILTER_IRQMASK_ISSET(i, &filter_irq))
        {
          count++;
        }
    }

  printf(" IRQ trace               : %s\n",
         (mode.type_mask & NOTE_FILTER_MODE_FLAG_IRQ) ?
          "off  (-i)" : "on  (+i)");
  if ((mode.type_mask & NOTE_FILTER_MODE_FLAG_IRQ) == 0)
    {
      printf("  Filtered IRQs          : %d\n", count);
    }
#endif

  return index;
}

/****************************************************************************
 * Name: trace_cmd_switch
 ****************************************************************************/

#ifdef CONFIG_SCHED_INSTRUMENTATION_SWITCH
static int trace_cmd_switch(int notefd, int index, int argc, FAR char **argv)
{
  bool enable;
  struct note_filter_mode_s mode;

  /* Usage: trace switch [+|-] */

  /* Get current filter setting */

  ioctl(notefd, NOTE_GETFILTER, (unsigned long)&mode);

  /* Parse the setting parameters */

  if (index < argc)
    {
      if (argv[index][0] == '-' || argv[index][0] == '+')
        {
          enable = (argv[index++][0] == '+');
          if (enable ==
              ((mode.type_mask & NOTE_FILTER_MODE_FLAG_SWITCH) == 0))
            {
              /* Already set */

              return index;
            }

          if (enable)
            {
              mode.type_mask &= ~NOTE_FILTER_MODE_FLAG_SWITCH;
            }
          else
            {
              mode.type_mask |= NOTE_FILTER_MODE_FLAG_SWITCH;
            }

          ioctl(notefd, NOTE_SETFILTER, (unsigned long)&mode);
        }
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_syscall
 ****************************************************************************/

#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
static int trace_cmd_syscall(int notefd, int index, int argc,
                             FAR char **argv)
{
  bool enable;
  bool modified = false;
  int syscallno;
  struct note_filter_syscall_s filter_syscall;
  int n;
  int count;

  /* Usage: trace syscall [{+|-}<syscallname>...] */

  /* Get current syscall filter setting */

  ioctl(notefd, NOTE_GETSYSCALLFILTER, (unsigned long)&filter_syscall);

  /* Parse the setting parameters */

  while (index < argc)
    {
      if (argv[index][0] != '-' && argv[index][0] != '+')
        {
          break;
        }

      enable = (argv[index][0] == '+');

      if (argv[index][1] == '*')
        {
          /* Mask or unmask all syscalls */

          if (enable)
            {
              NOTE_FILTER_SYSCALLMASK_ZERO(&filter_syscall);
            }
          else
            {
              NOTE_FILTER_SYSCALLMASK_FILL(&filter_syscall);
            }
        }
      else
        {
          /* Check whether the given pattern matches for each syscall names */

          for (syscallno = 0; syscallno < SYS_nsyscalls; syscallno++)
            {
              if (fnmatch(&argv[index][1], g_funcnames[syscallno], 0))
                {
                  continue;
                }

              /* If matches, update the masked syscall number list */

              if (enable)
                {
                  NOTE_FILTER_SYSCALLMASK_CLR(syscallno, &filter_syscall);
                }
              else
                {
                  NOTE_FILTER_SYSCALLMASK_SET(syscallno, &filter_syscall);
                }
            }
        }

      index++;
      modified = true;
    }

  if (modified)
    {
      /* Update current syscall filter setting */

      ioctl(notefd, NOTE_SETSYSCALLFILTER, (unsigned long)&filter_syscall);
    }
  else
    {
      /* If no parameter, display current setting. */

      for (count = n = 0; n < SYS_nsyscalls; n++)
        {
          if (NOTE_FILTER_SYSCALLMASK_ISSET(n, &filter_syscall))
            {
              count++;
            }
        }

      printf("Filtered Syscalls: %d\n", count);

      for (n = 0; n < SYS_nsyscalls; n++)
        {
          if (NOTE_FILTER_SYSCALLMASK_ISSET(n, &filter_syscall))
            {
              printf("  %s\n", g_funcnames[n]);
            }
        }
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_irq
 ****************************************************************************/

#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
static int trace_cmd_irq(int notefd, int index, int argc, FAR char **argv)
{
  bool enable;
  bool modified = false;
  int irqno;
  FAR char *endptr;
  struct note_filter_irq_s filter_irq;
  int n;
  int count;

  /* Usage: trace irq [{+|-}<irqnum>...] */

  /* Get current irq filter setting */

  ioctl(notefd, NOTE_GETIRQFILTER, (unsigned long)&filter_irq);

  /* Parse the setting parameters */

  while (index < argc)
    {
      if (argv[index][0] != '-' && argv[index][0] != '+')
        {
          break;
        }

      enable = (argv[index][0] == '+');

      if (argv[index][1] == '*')
        {
          /* Mask or unmask all IRQs */

          if (enable)
            {
              NOTE_FILTER_IRQMASK_ZERO(&filter_irq);
            }
          else
            {
              NOTE_FILTER_IRQMASK_FILL(&filter_irq);
            }
        }
      else
        {
          /* Get IRQ number */

          irqno = strtoul(&argv[index][1], &endptr, 0);
          if (endptr == &argv[index][1] || *endptr != '\0' ||
              irqno >= NR_IRQS)
            {
              fprintf(stderr,
                      "trace irq: invalid argument '%s'\n", argv[index]);
              return ERROR;
            }

          /* Update the masked IRQ number list */

          if (enable)
            {
              NOTE_FILTER_IRQMASK_CLR(irqno, &filter_irq);
            }
          else
            {
              NOTE_FILTER_IRQMASK_SET(irqno, &filter_irq);
            }
        }

      index++;
      modified = true;
    }

  if (modified)
    {
      /* Update current irq filter setting */

      ioctl(notefd, NOTE_SETIRQFILTER, (unsigned long)&filter_irq);
    }
  else
    {
      /* If no parameter, display current setting. */

      for (count = n = 0; n < NR_IRQS; n++)
        {
          if (NOTE_FILTER_IRQMASK_ISSET(n, &filter_irq))
            {
              count++;
            }
        }

      printf("Filtered IRQs: %d\n", count);

      for (n = 0; n < NR_IRQS; n++)
        {
          if (NOTE_FILTER_IRQMASK_ISSET(n, &filter_irq))
            {
              printf("  %d\n", n);
            }
        }
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_print
 ****************************************************************************/

#ifdef CONFIG_SCHED_INSTRUMENTATION_DUMP
static int trace_cmd_print(int notefd, int index, int argc, FAR char **argv)
{
  struct note_filter_tag_s filter_tag;
  bool modified = false;
  bool enable;

  /* Usage: trace print [+|-] */

  /* Get current filter setting */

  ioctl(notefd, NOTE_GETTAGFILTER, (unsigned long)&filter_tag);

  /* Parse the setting parameters */

  while (index < argc)
    {
      if (argv[index][0] == '-' || argv[index][0] == '+')
        {
          enable = (argv[index][0] == '+');
          if (argv[index][1] == '*')
            {
              /* Mask or unmask all dump events */

              modified = true;
              if (enable)
                {
                  NOTE_FILTER_TAGMASK_ZERO(&filter_tag);
                }
              else
                {
                  NOTE_FILTER_TAGMASK_FILL(&filter_tag);
                }
            }
          else
            {
              FAR char *endptr;
              int tag;

              /* Get tag number */

              tag = strtoul(&argv[index][1], &endptr, 0);
              if (endptr == &argv[index][1] || *endptr != '\0' ||
                  tag >= NOTE_TAG_LAST)
                {
                  fprintf(stderr,
                          "trace print: invalid argument '%s'\n",
                          argv[index]);
                  return ERROR;
                }

              /* Update the masked tag number list */

              if (enable)
                {
                  NOTE_FILTER_TAGMASK_CLR(tag, &filter_tag);
                }
              else
                {
                  NOTE_FILTER_TAGMASK_SET(tag, &filter_tag);
                }
            }

          index++;
          modified = true;
        }
      else
        {
          break;
        }
    }

  if (modified)
    {
      ioctl(notefd, NOTE_SETTAGFILTER, (unsigned long)&filter_tag);
    }
  else
    {
      int n;

      printf("Filtered Tags:");
      for (n = 0; n < NOTE_TAG_LAST; n++)
        {
          if (NOTE_FILTER_TAGMASK_ISSET(n, &filter_tag))
            {
              printf("  %d", n);
            }
        }

      printf("\n");
    }

  return index;
}
#endif

/****************************************************************************
 * Name: trace_cmd_filter
 ****************************************************************************/

#ifdef CONFIG_SCHED_INSTRUMENTATION_FILTER
static int trace_cmd_filter(int notefd, int index, int argc, FAR char **argv)
{
  struct note_filter_mode_s mode;
  bool modified = false;
  bool enable;

  /* Usage: trace filter [+|-] */

  /* Get current filter setting */

  ioctl(notefd, NOTE_GETFILTER, (unsigned long)&mode);

  /* Parse the setting parameters */

  while (index < argc)
    {
      if (argv[index][0] == '-' || argv[index][0] == '+')
        {
          enable = (argv[index][0] == '+');
          if (argv[index][1] == '*')
            {
              /* Mask or unmask all dump events */

              modified = true;
              if (enable)
                {
                  NOTE_FILTER_TYPEMASK_ZERO(&mode);
                }
              else
                {
                  NOTE_FILTER_TYPEMASK_FILL(&mode);
                }
            }
          else
            {
              FAR char *endptr;
              int type;

              /* Get type number */

              type = strtoul(&argv[index][1], &endptr, 0);
              if (endptr == &argv[index][1] || *endptr != '\0' ||
                  type >= NOTE_TYPE_LAST)
                {
                  fprintf(stderr, "trace filter: invalid argument %s\n",
                          argv[index]);
                  return ERROR;
                }

              if (enable)
                {
                  NOTE_FILTER_TYPEMASK_CLR(type, &mode);
                }
              else
                {
                  NOTE_FILTER_TYPEMASK_SET(type, &mode);
                }
            }

          index++;
          modified = true;
        }
      else
        {
          break;
        }
    }

  if (modified)
    {
      ioctl(notefd, NOTE_SETFILTER, (unsigned long)&mode);
    }
  else
    {
      printf("Filter is set to: %016" PRIx64 "\n", mode.type_mask);
    }

  return index;
}
#endif

/****************************************************************************
 * Name: show_usage
 ****************************************************************************/

static void show_usage(void)
{
  fprintf(stderr,
          "\nUsage: trace [-n <name>] <subcommand>...\n"
          "Options:\n"
          " -n <name>                           :"
                                " Specify note driver name (default: ram)\n"
          "Subcommand:\n"
          " start   [-c][<duration>]            :"
                                " Start task tracing\n"
          " stop                                :"
                                " Stop task tracing\n"
#ifdef CONFIG_SYSTEM_SYSTEM
          " cmd     [-c] <command> [<args>...]  :"
                                " Get the trace while running <command>\n"
#endif
#ifdef CONFIG_DRIVERS_NOTERAM
          " dump    [-b][-c][<filename>]        :"
                                " Output the trace result\n"
#endif
          " mode    [{+|-}{o|w|s|a|i|d}...]     :"
                                " Set task trace options\n"
#ifdef CONFIG_SCHED_INSTRUMENTATION_FILTER
          " filter  [+|-]type                   :"
                                " Configure trace filter\n"
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_SWITCH
          " switch  [+|-]                       :"
                                " Configure switch trace filter\n"
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
          " syscall [{+|-}<syscallname>...]     :"
                                " Configure syscall trace filter\n"
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
          " irq     [{+|-}<irqnum>...]          :"
                                " Configure IRQ trace filter\n"
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_DUMP
          " print   [{+|-}<tag>...]             :"
                                " Configure dump trace filter\n"
#endif
         );

  fflush(stderr);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int notefd;
  int exitcode = EXIT_FAILURE;
  int i = 1;
  char devpath[PATH_MAX];
  char name[NAME_MAX] = "ram";

  /* Parse command line arguments */

  if (argc > 1)
    {
      if (strcmp(argv[i], "-n") == 0)
        {
          strlcpy(name, argv[++i], NAME_MAX);
          i++;
        }
    }

  /* Open note driver device */

  snprintf(devpath, sizeof(devpath), "/dev/note/%s", name);
  notefd = open(devpath, O_RDWR);
  if (notefd < 0)
    {
      fprintf(stderr, "trace: cannot open %s\n", devpath);
      goto errout;
    }

  if (i >= argc)
    {
      /* No subcommand - show current mode */

      trace_cmd_mode(notefd, name, 0, 0, NULL);
    }

  while (i < argc)
    {
      if (strcmp(argv[i], "start") == 0)
        {
          i = trace_cmd_start(notefd, i + 1, argc, argv);
        }
      else if (strcmp(argv[i], "stop") == 0)
        {
          i++;
          note_enable(notefd, false);
        }
#ifdef CONFIG_DRIVERS_NOTERAM
      else if (strcmp(argv[i], "dump") == 0)
        {
          i = trace_cmd_dump(notefd, i + 1, argc, argv);
        }
#endif
#ifdef CONFIG_SYSTEM_SYSTEM
      else if (strcmp(argv[i], "cmd") == 0)
        {
          i = trace_cmd_cmd(notefd, i + 1, argc, argv);
        }
#endif
      else if (strcmp(argv[i], "mode") == 0)
        {
          i = trace_cmd_mode(notefd, name, i + 1, argc, argv);
        }
#ifdef CONFIG_SCHED_INSTRUMENTATION_FILTER
      else if (strcmp(argv[i], "filter") == 0)
        {
          i = trace_cmd_filter(notefd, i + 1, argc, argv);
        }
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_SWITCH
      else if (strcmp(argv[i], "switch") == 0)
        {
          i = trace_cmd_switch(notefd, i + 1, argc, argv);
        }
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_SYSCALL
      else if (strcmp(argv[i], "syscall") == 0)
        {
          i = trace_cmd_syscall(notefd, i + 1, argc, argv);
        }
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_IRQHANDLER
      else if (strcmp(argv[i], "irq") == 0)
        {
          i = trace_cmd_irq(notefd, i + 1, argc, argv);
        }
#endif
#ifdef CONFIG_SCHED_INSTRUMENTATION_DUMP
      else if (strcmp(argv[i], "print") == 0)
        {
          i = trace_cmd_print(notefd, i + 1, argc, argv);
        }
#endif
      else
        {
          show_usage();
          goto errout_with_close;
        }

      if (i < 0)
        {
          goto errout_with_close;
        }
    }

  /* Close note */

errout_with_close:
  close(notefd);

errout:
  return exitcode;
}
