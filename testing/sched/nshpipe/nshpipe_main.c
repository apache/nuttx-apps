/****************************************************************************
 * apps/testing/sched/nshpipe/nshpipe_main.c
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

/* A test of Ctrl-C and Ctrl-Z for the commands and pipelines of NSH.  The
 * test starts "sh" on the slave of a pseudo-terminal, types commands on the
 * master and reads what the programs print.  The programs are this program
 * again.  The test waits for the text of a program and for the foreground
 * process group of the terminal, and not for a time: except for STOP_TIME,
 * the time limits below are for a failure only.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME          "nshpipe"

#define CTRL_C        "\003"
#define CTRL_Z        "\032"

#define LIMIT_START   10000  /* ms for a program to start */
#define LIMIT_END     3000   /* ms for the effect of Ctrl-C */
#define STEP          20     /* ms between two looks at a state */
#define STOP_TIME     200    /* ms for Ctrl-Z to stop a program, which is an
                              * error: nothing shows that it did not stop
                              */

#define MAXPROGS      3

/* The flags of a case */

#define BACKGROUND    0x01   /* The pipeline runs in the background */
#define FIRST_ENDED   0x02   /* The first program ends before the second
                              * starts
                              */
#define STOP_FIRST    0x04   /* Type Ctrl-Z before Ctrl-C */
#define NESTED        0x08   /* Type the command in a third shell */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct nshpipe_s
{
  FAR const char *self;   /* The name of this program */
  int             master; /* The master of the pseudo-terminal */
  int             slave;  /* The slave, to read its foreground group */
  int             fails;  /* The number of failed cases */
  bool            verbose;
  size_t          len;
  char            buf[1024]; /* The text since the last command */
};

struct nshpipe_case_s
{
  FAR const char *name;
  FAR const char *cmd;    /* The command, '@' is the name of this program */
  int             nprogs; /* The number of programs that Ctrl-C ends */
  int             flags;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct nshpipe_case_s g_cases[] =
{
  {
    "a", "@ hold", 1, 0
  },
  {
    "a >f", "@ hold >/dev/null", 1, 0
  },
  {
    "a (b)", "@ child", 1, 0
  },
  {
    "sh a", "sh -c \"@ hold\"", 1, 0
  },
  {
    "sh a >f", "sh -c \"@ hold\" >/dev/null", 1, 0
  },
  {
    "sh (sh a)", "sh -c \"sh -c '@ hold >/dev/null' >/dev/null\"", 1, 0
  },
#ifndef CONFIG_NSH_DISABLE_TIME
  {
    "time a", "time \"@ hold\"", 1, 0
  },
#endif
#ifdef CONFIG_NSH_CMDPARMS
  {
    "`a`", "@ mark `@ hold`", 1, 0
  },
#endif
#ifdef CONFIG_TTY_SIGTSTP
  {
    "^Z a", "@ hold", 1, STOP_FIRST
  },
  {
    "^Z a (b)", "@ child", 1, STOP_FIRST
  },
  {
    "^Z sh a", "sh -c \"@ hold\"", 1, STOP_FIRST
  },
#endif
  {
    "nested a", "@ hold", 1, NESTED
  },
  {
    "a &", "@ hold &", 1, BACKGROUND
  },
#ifdef CONFIG_NSH_PIPELINE
  {
    "a | b", "@ hold | @ hold", 2, 0
  },
  {
    "a | cat", "@ hold | cat", 1, 0
  },
  {
    "a | b | c", "@ hold | @ hold | @ hold", 3, 0
  },
  {
    "a >f | b", "@ hold >/dev/null | @ hold", 2, 0
  },
  {
    "a | b >f", "@ hold | @ hold >/dev/null", 2, 0
  },
  {
    "a | cat >f", "@ hold | cat >/dev/null", 1, 0
  },
  {
    "a | sh b", "@ hold | sh -c \"@ hold\"", 2, 0
  },
  {
    "sh (a | b)", "sh -c \"@ hold | @ hold\"", 2, 0
  },
#ifdef CONFIG_TTY_SIGTSTP
  {
    "^Z a | cat", "@ hold | cat", 1, STOP_FIRST
  },
#endif
#ifdef CONFIG_NSH_CMDPARMS
  {
    "ended | b", "@ quit | @ hold `@ key`", 1, FIRST_ENDED
  },
  {
    "ended|b|c", "@ quit | @ hold `@ key` | @ hold", 2, FIRST_ENDED
  },
#endif
  {
    "nested a|b", "@ hold | @ hold", 2, NESTED
  },
  {
    "a | b &", "@ hold | @ hold &", 2, BACKGROUND
  },
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* The programs of the pipelines.  They write to the terminal with stderr,
 * because stdout can be a pipe.
 */

static void hold_sigint(int signo)
{
  dprintf(STDERR_FILENO, "[int %d]\n", getpid());
  _exit(0);
}

static int program_main(FAR char *self, FAR const char *cmd)
{
  FAR char *argv[3];
  pid_t pid;
  char c;

  if (strcmp(cmd, "hold") == 0)
    {
      /* Wait for SIGINT */

      signal(SIGINT, hold_sigint);
      dprintf(STDERR_FILENO, "[up %d]\n", getpid());
      for (; ; )
        {
          pause();
        }
    }
  else if (strcmp(cmd, "child") == 0)
    {
      /* Run "hold" in a child, in the process group of this program */

      argv[0] = self;
      argv[1] = "hold";
      argv[2] = NULL;
      if (posix_spawnp(&pid, self, NULL, NULL, argv, environ) == 0)
        {
          while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
            {
            }
        }
    }
  else if (strcmp(cmd, "quit") == 0)
    {
      /* End at once.  The parent is the shell of this pipeline stage. */

      dprintf(STDERR_FILENO, "[quit %d]\n", getppid());
    }
  else if (strcmp(cmd, "key") == 0)
    {
      /* Wait for a key of the terminal.  NSH runs this while it reads the
       * command line, so the next program does not start before.
       */

      read(STDIN_FILENO, &c, 1);
      printf("x\n");
    }
  else if (strcmp(cmd, "mark") == 0)
    {
      dprintf(STDERR_FILENO, "[mark %d]\n", getpid());
    }

  return 0;
}

/* Read the terminal for at most ms */

static void term_read(FAR struct nshpipe_s *t, int ms)
{
  struct pollfd pfd;
  ssize_t n;

  pfd.fd     = t->master;
  pfd.events = POLLIN;
  if (poll(&pfd, 1, ms) <= 0 || (pfd.revents & POLLIN) == 0)
    {
      return;
    }

  if (t->len >= sizeof(t->buf) - 1)
    {
      /* Only a failure prints so much */

      t->len = 0;
    }

  n = read(t->master, &t->buf[t->len], sizeof(t->buf) - 1 - t->len);
  if (n > 0)
    {
      if (t->verbose)
        {
          fwrite(&t->buf[t->len], 1, n, stdout);
        }

      t->len += n;
      t->buf[t->len] = '\0';
    }
}

/* Wait until text is on the terminal for the time number count (1...).
 * Return the number that comes after it, or -1.
 */

static int term_wait(FAR struct nshpipe_s *t, FAR const char *text,
                     int count, int limit)
{
  FAR char *p;
  int ms = 0;
  int i;

  for (; ; )
    {
      p = t->buf;
      for (i = 0; i < count && p != NULL; i++)
        {
          p = strstr(i > 0 ? p + 1 : p, text);
        }

      /* A program can write a line in more than one part */

      if (p != NULL && (text[0] != '[' || strchr(p, ']') != NULL))
        {
          return atoi(p + strlen(text));
        }

      if (ms >= limit)
        {
          return -1;
        }

      term_read(t, STEP);
      ms += STEP;
    }
}

static void term_type(FAR struct nshpipe_s *t, FAR const char *keys)
{
  /* One key after the other, as a person does */

  while (*keys != '\0')
    {
      write(t->master, keys++, 1);
    }
}

/* Type a command and Enter */

static void term_command(FAR struct nshpipe_s *t, FAR const char *cmd)
{
  char line[LINE_MAX];
  size_t len = 0;

  for (; *cmd != '\0' && len < sizeof(line) - 1; cmd++)
    {
      if (*cmd == '@')
        {
          len += strlcpy(&line[len], t->self, sizeof(line) - len);
        }
      else
        {
          line[len++] = *cmd;
        }
    }

  line[MIN(len, sizeof(line) - 1)] = '\0';
  t->len    = 0;
  t->buf[0] = '\0';
  term_type(t, line);
  term_type(t, "\r");
}

static bool term_prompt(FAR struct nshpipe_s *t, int limit)
{
  return term_wait(t, CONFIG_NSH_PROMPT_STRING, 1, limit) >= 0;
}

/* Wait until a program of the pipeline is in the foreground process group
 * of the terminal (or is the process that gets the signals).
 */

static void term_foreground(FAR struct nshpipe_s *t, FAR const pid_t *pid,
                            int nprogs)
{
  pid_t pgrp;
  int ms;
  int i;

  for (ms = 0; ms < LIMIT_END; ms += STEP)
    {
      pgrp = tcgetpgrp(t->slave);
      for (i = 0; i < nprogs && pgrp > 0; i++)
        {
          if (pgrp == pid[i] || pgrp == getpgid(pid[i]))
            {
              return;
            }
        }

      term_read(t, STEP);
    }
}

/* Type the command of a case, and wait until its programs run */

static void case_start(FAR struct nshpipe_s *t,
                       FAR const struct nshpipe_case_s *c, FAR pid_t *pid)
{
  int ms;
  int i;

  term_command(t, c->cmd);

  if ((c->flags & FIRST_ENDED) != 0)
    {
      /* Wait until the shell of the first program has ended.  Then its
       * process group is gone.  Only then let NSH start the second program.
       */

      pid[0] = term_wait(t, "[quit ", 1, LIMIT_START);
      for (ms = 0; getpgid(pid[0]) >= 0 && ms < LIMIT_START; ms += STEP)
        {
          usleep(STEP * 1000);
        }

      printf(NAME ": %-10s the shell %d of the first program: %s\n",
             c->name, pid[0], getpgid(pid[0]) < 0 ? "ended" : "runs FAIL");
      term_type(t, "x");
    }

  for (i = 0; i < c->nprogs; i++)
    {
      pid[i] = term_wait(t, "[up ", i + 1, LIMIT_START);
    }

  if ((c->flags & BACKGROUND) != 0)
    {
      term_prompt(t, LIMIT_START);
    }
  else
    {
      term_foreground(t, pid, c->nprogs);
    }
}

/* Return true if the shell runs the next command */

static bool term_next(FAR struct nshpipe_s *t)
{
  term_command(t, "@ mark");
  return term_wait(t, "[mark ", 1, LIMIT_START) >= 0 &&
         term_prompt(t, LIMIT_START);
}

/* Run a case.  Return false if the shell does not answer after it. */

static bool case_run(FAR struct nshpipe_s *t,
                     FAR const struct nshpipe_case_s *c)
{
  pid_t pid[MAXPROGS];
  pid_t pgrp;
  bool background = (c->flags & BACKGROUND) != 0;
  bool group = true;
  bool idle;
  bool next;
  bool ok;
  int alive = 0;
  int nint = 0;
  int i;

  for (i = 0; i < 2 && (c->flags & NESTED) != 0; i++)
    {
      term_command(t, "sh");
      term_prompt(t, LIMIT_START);
    }

  case_start(t, c, pid);
  if (!background)
    {
      /* The program sees that its process group is in the foreground */

      group = tcgetpgrp(t->slave) == getpgid(pid[c->nprogs - 1]);
    }

  if ((c->flags & STOP_FIRST) != 0)
    {
      term_type(t, CTRL_Z);
      usleep(STOP_TIME * 1000);
    }

  term_type(t, CTRL_C);

  if (!background)
    {
      while (nint < c->nprogs &&
             term_wait(t, "[int ", nint + 1, LIMIT_END) >= 0)
        {
          nint++;
        }

      if (nint < c->nprogs)
        {
          /* End the programs that did not get the signal */

          for (i = 0; i < c->nprogs; i++)
            {
              pgrp = pid[i] > 0 ? getpgid(pid[i]) : -1;
              if (pgrp > 0)
                {
                  /* Continue also the shell of the program, but not NSH */

                  if (pgrp != getpgrp())
                    {
                      killpg(pgrp, SIGCONT);
                    }

                  kill(pid[i], SIGKILL);
                }
            }
        }

      term_prompt(t, LIMIT_START);
    }

  /* At the prompt the terminal has no foreground process group, and NSH
   * runs the next command.
   */

  idle = tcgetpgrp(t->slave) < 0;
  next = term_next(t);

  if (background)
    {
      /* That Ctrl-C was at the prompt: no program gets it */

      nint = term_wait(t, "[int ", 1, 0) >= 0;
      for (i = 0; i < c->nprogs; i++)
        {
          if (pid[i] > 0)
            {
              alive += kill(pid[i], 0) == 0;
              kill(pid[i], SIGKILL);
            }
        }

      ok = nint == 0 && alive == c->nprogs && idle && next;
    }
  else
    {
      for (i = 0; i < 2 && (c->flags & NESTED) != 0 && next; i++)
        {
          term_command(t, "exit");
          next = term_prompt(t, LIMIT_START) && term_next(t);
        }

      ok = nint == c->nprogs && group && idle && next;
    }

  printf(NAME ": %-10s Ctrl-C ended %d of %d, foreground group %d, "
         "terminal free %d, next command %d %s\n", c->name, nint,
         c->nprogs, group, idle, next, ok ? "PASS" : "FAIL");
  t->fails += !ok;
  return next;
}

/* Start an interactive shell on the slave */

static pid_t shell_start(int slave)
{
  FAR char *argv[2];
  posix_spawn_file_actions_t actions;
  pid_t pid;
  int ret;

  argv[0] = "sh";
  argv[1] = NULL;

  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, slave, STDIN_FILENO);
  posix_spawn_file_actions_adddup2(&actions, slave, STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, slave, STDERR_FILENO);
  ret = posix_spawnp(&pid, argv[0], &actions, NULL, argv, environ);
  posix_spawn_file_actions_destroy(&actions);
  if (ret != 0)
    {
      printf(NAME ": cannot start sh: %d FAIL\n", ret);
      return -1;
    }

  return pid;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR struct nshpipe_s *t;
  FAR char *name = NULL;
  pid_t pid = -1;
  int ret;
  int i;

  if (argc > 1 && strcmp(argv[1], "-v") != 0)
    {
      return program_main(argv[0], argv[1]);
    }

  t = calloc(1, sizeof(*t));
  if (t == NULL)
    {
      return EXIT_FAILURE;
    }

  t->self    = basename(argv[0]);
  t->verbose = argc > 1;
  t->slave   = -1;
  t->master  = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
  if (t->master >= 0 && grantpt(t->master) == 0 && unlockpt(t->master) == 0)
    {
      name = ptsname(t->master);
    }

  if (name != NULL)
    {
      t->slave = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    }

  if (t->slave >= 0)
    {
      pid = shell_start(t->slave);
    }

  if (pid < 0 || !term_prompt(t, LIMIT_START))
    {
      printf(NAME ": no shell on a pseudo-terminal FAIL\n");
      t->fails++;
      if (pid > 0)
        {
          kill(pid, SIGKILL);
        }
    }
  else
    {
      for (i = 0; i < nitems(g_cases); i++)
        {
          if (!case_run(t, &g_cases[i]))
            {
              printf(NAME ": the shell does not answer, stop\n");
              kill(pid, SIGKILL);
              break;
            }
        }

      if (i == nitems(g_cases))
        {
          term_command(t, "exit");
        }
    }

  if (pid > 0)
    {
      waitpid(pid, NULL, 0);
    }

  close(t->slave);
  close(t->master);
  printf(NAME ": done, %d failed\n", t->fails);
  ret = t->fails != 0;
  free(t);
  return ret;
}
