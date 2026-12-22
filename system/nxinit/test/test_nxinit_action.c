/****************************************************************************
 * apps/system/nxinit/test/test_nxinit_action.c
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
#include <nuttx/list.h>
#include <nuttx/power/pm.h>

#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/boardctl.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <cmocka.h>

#include "../action.h"
#include "../builtin.h"
#include "test_nxinit.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_MNT "/nxinit_test_mnt"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Build an empty action manager, ready to accept "on <event>" sections
 * through init_action_parse().
 */

static void action_manager_init(FAR struct action_manager_s *am)
{
  memset(am, 0, sizeof(*am));
  list_initialize(&am->actions);
  list_initialize(&am->ready_actions);
  am->pid_running = -1;
}

/* Return true if any action is currently on the ready queue. */

static bool action_manager_has_ready(FAR struct action_manager_s *am)
{
  return !list_is_empty(&am->ready_actions);
}

/* init_action_parse()/parse_event() strdup() each event's key/value and
 * calloc() both the action and its commands (whose argv entries are in
 * turn strdup'd via init_parse_arguments(..., true, ...)). None of that
 * is released by the code under test itself (init never tears down its
 * action manager), so release it here, mirroring
 * service_manager_free_all() in test_nxinit_service.c.
 */

static void action_manager_free_all(FAR struct action_manager_s *am)
{
  FAR struct action_s *a;
  FAR struct action_s *atmp;
  FAR struct action_cmd_s *cmd;
  FAR struct action_cmd_s *cmdtmp;
  size_t i;
  int j;

  list_for_every_entry_safe(&am->actions, a, atmp, struct action_s, node)
    {
      for (i = 0; i < nitems(a->events); i++)
        {
          if (a->events[i].key)
            {
              free((FAR void *)a->events[i].key);
            }

          if (a->events[i].value)
            {
              free(a->events[i].value);
            }
        }

      list_for_every_entry_safe(&a->cmds, cmd, cmdtmp,
                                struct action_cmd_s, node)
        {
          for (j = 0; j < cmd->argc; j++)
            {
              free(cmd->argv[j]);
            }

          list_delete(&cmd->node);
          free(cmd);
        }

      list_delete(&a->node);
      free(a);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nxinit_action_event_match_exact
 *
 * Description:
 *   An "on property:key=value" action becomes ready only when the exact
 *   key/value pair is triggered.
 ****************************************************************************/

void test_nxinit_action_event_match_exact(FAR void **state)
{
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on property:sys.boot.reason=bootloader";
  char cmd[] = "  trigger done";

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, cmd), 0);

  assert_false(action_manager_has_ready(&am));

  init_action_trigger_event(&am, "sys.boot.reason", "other");
  assert_false(action_manager_has_ready(&am));

  init_action_trigger_event(&am, "sys.boot.reason", "bootloader");
  assert_true(action_manager_has_ready(&am));

  action_manager_free_all(&am);
}

/****************************************************************************
 * Name: test_nxinit_action_event_match_invert
 *
 * Description:
 *   An "on property:key!=value" action becomes ready when the value
 *   triggered is anything other than the configured one.
 ****************************************************************************/

void test_nxinit_action_event_match_invert(FAR void **state)
{
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on property:sys.boot.reason!=bootloader";
  char cmd[] = "  trigger done";

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, cmd), 0);

  init_action_trigger_event(&am, "sys.boot.reason", "bootloader");
  assert_false(action_manager_has_ready(&am));

  init_action_trigger_event(&am, "sys.boot.reason", "coldboot");
  assert_true(action_manager_has_ready(&am));

  action_manager_free_all(&am);
}

/****************************************************************************
 * Name: test_nxinit_action_event_match_fnmatch
 *
 * Description:
 *   Event values support fnmatch() wildcards, e.g. "bootloader*" matches
 *   any value with that prefix.
 ****************************************************************************/

void test_nxinit_action_event_match_fnmatch(FAR void **state)
{
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on property:sys.boot.reason=bootloader*";
  char cmd[] = "  trigger done";

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, cmd), 0);

  init_action_trigger_event(&am, "sys.boot.reason", "recovery");
  assert_false(action_manager_has_ready(&am));

  init_action_trigger_event(&am, "sys.boot.reason", "bootloader_ota");
  assert_true(action_manager_has_ready(&am));

  action_manager_free_all(&am);
}

/****************************************************************************
 * Name: test_nxinit_action_event_and_semantics
 *
 * Description:
 *   When an action has multiple events ("on evA && evB"), it only
 *   becomes ready once every event has been satisfied, not just the
 *   most recently triggered one.
 ****************************************************************************/

void test_nxinit_action_event_and_semantics(FAR void **state)
{
#if CONFIG_SYSTEM_NXINIT_ACTION_EVENTS_MAX > 1
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] =
    "on property:sys.boot.reason=bootloader && property:sys.net.ready=1";
  char cmd[] = "  trigger done";

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, cmd), 0);

  init_action_trigger_event(&am, "sys.boot.reason", "bootloader");
  assert_false(action_manager_has_ready(&am));

  init_action_trigger_event(&am, "sys.net.ready", "1");
  assert_true(action_manager_has_ready(&am));

  action_manager_free_all(&am);
#else
  /* Multi-event actions ("on evA && evB") need at least 2 event slots
   * per action, gated the same way builtin.c gates "setprop". With the
   * default CONFIG_SYSTEM_NXINIT_ACTION_EVENTS_MAX=1 there is nothing
   * to exercise here.
   */

  skip();
#endif
}

/****************************************************************************
 * Name: test_nxinit_action_empty_skipped
 *
 * Description:
 *   An "on" section that holds no command must never reach the ready
 *   queue. init_action_run_command() takes the head of the ready
 *   action's command list, which list_peek_head_type() reports as NULL
 *   for an empty list, and then dereferences it.
 ****************************************************************************/

void test_nxinit_action_empty_skipped(FAR void **state)
{
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on property:sys.boot.reason=bootloader";

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);

  init_action_trigger_event(&am, "sys.boot.reason", "bootloader");
  assert_false(action_manager_has_ready(&am));
  assert_int_equal(init_action_run_command(&am), INT_MAX);

  action_manager_free_all(&am);
}

/****************************************************************************
 * Name: test_nxinit_action_command_trim
 *
 * Description:
 *   Blanks before a "||" operator are not folded into the last argument
 *   when the argument limit is reached.
 ****************************************************************************/

void test_nxinit_action_command_trim(FAR void **state)
{
#if CONFIG_SYSTEM_NXINIT_ACTION_CMD_ARGS_MAX >= 7
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on boot";
  char line[] = "mount -t littlefs -o autoformat /dev/data /data "
                "|| mount -t littlefs -o forceformat /dev/data /data";
  FAR struct action_s *a;
  FAR struct action_cmd_s *cmd;
  FAR struct action_cmd_s *next;

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, line), 0);

  a = list_peek_head_type(&am.actions, struct action_s, node);
  assert_non_null(a);
  cmd = list_peek_head_type(&a->cmds, struct action_cmd_s, node);
  assert_non_null(cmd);
  assert_int_equal(cmd->argc, 7);
  assert_string_equal(cmd->argv[6], "/data");
  assert_null(cmd->argv[cmd->argc]);

  next = list_next_entry(cmd, struct action_cmd_s, node);
  assert_int_equal(next->argc, 7);
  assert_string_equal(next->argv[6], "/data");
  assert_int_equal(next->op, CMD_OP_OR);

  action_manager_free_all(&am);
#else
  skip();
#endif
}

/****************************************************************************
 * Name: test_nxinit_action_command_args_max
 *
 * Description:
 *   A command with CONFIG_SYSTEM_NXINIT_ACTION_CMD_ARGS_MAX arguments keeps
 *   every argument, and the spare slot stays NULL for posix_spawnp().
 ****************************************************************************/

void test_nxinit_action_command_args_max(FAR void **state)
{
  struct action_manager_s am;
  struct parser_s parser =
    {
      "on", init_action_parse, NULL, &am
    };

  char section[] = "on init";
  char line[32 + 8 * CONFIG_SYSTEM_NXINIT_ACTION_CMD_ARGS_MAX] = "cmd";
  char arg[16];
  FAR struct action_s *a;
  FAR struct action_cmd_s *cmd;
  int i;

  for (i = 1; i < CONFIG_SYSTEM_NXINIT_ACTION_CMD_ARGS_MAX; i++)
    {
      snprintf(arg, sizeof(arg), " a%d", i);
      strlcat(line, arg, sizeof(line));
    }

  action_manager_init(&am);

  assert_int_equal(init_action_parse(&parser, true, section), 0);
  assert_int_equal(init_action_parse(&parser, false, line), 0);

  a = list_peek_head_type(&am.actions, struct action_s, node);
  assert_non_null(a);
  cmd = list_peek_head_type(&a->cmds, struct action_cmd_s, node);
  assert_non_null(cmd);
  assert_int_equal(cmd->argc, CONFIG_SYSTEM_NXINIT_ACTION_CMD_ARGS_MAX);
  assert_string_equal(cmd->argv[0], "cmd");

  for (i = 1; i < cmd->argc; i++)
    {
      snprintf(arg, sizeof(arg), "a%d", i);
      assert_string_equal(cmd->argv[i], arg);
    }

  assert_null(cmd->argv[cmd->argc]);

  action_manager_free_all(&am);
}

/****************************************************************************
 * Name: test_nxinit_action_builtin_mount
 *
 * Description:
 *   "mount" mounts a tmpfs and passes the flags of its flag word and its
 *   option list to mount(), "umount" unmounts it, and an unknown flag
 *   fails with -EINVAL.  The same with
 *   the NSH form "mount -t <type> -o <options> <dir>".  A line in neither
 *   form fails with -EINVAL.
 ****************************************************************************/

void test_nxinit_action_builtin_mount(FAR void **state)
{
#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_FS_TMPFS)
  FAR char *mnt[] =
    {
      "mount", "tmpfs", "none", TEST_MNT, "nosuid", "noexec,size=1", NULL
    };

  FAR char *bad[] =
    {
      "mount", "tmpfs", "none", TEST_MNT, "bogus", "size=1", NULL
    };

  FAR char *umnt[] =
    {
      "umount", TEST_MNT, NULL
    };

  FAR char *nshmnt[] =
    {
      "mount", "-t", "tmpfs", "-o", "noexec,size=1", TEST_MNT, NULL
    };

  FAR char *nshbad[] =
    {
      "mount", "-t", "tmpfs", "-x", TEST_MNT, NULL
    };

  FAR char *shortline[] =
    {
      "mount", "tmpfs", TEST_MNT, NULL
    };

  struct action_manager_s am;
  struct statfs sfs;
  struct stat st;
  int fd;
  int i;

  action_manager_init(&am);

  assert_int_equal(init_builtin_run(&am, 6, mnt), 0);
  assert_string_equal(mnt[5], "noexec,size=1");
  assert_int_equal(statfs(TEST_MNT, &sfs), 0);
  assert_int_equal(sfs.f_type, TMPFS_MAGIC);

  /* With "noexec" in the options, stat() reports no execute permission */

  fd = open(TEST_MNT "/file", O_CREAT | O_WRONLY, 0755);
  assert_true(fd >= 0);
  close(fd);
  assert_int_equal(stat(TEST_MNT "/file", &st), 0);
  assert_int_equal(st.st_mode & S_IXUSR, 0);
  unlink(TEST_MNT "/file");

  assert_int_equal(init_builtin_run(&am, 2, umnt), 0);
  assert_int_not_equal(statfs(TEST_MNT, &sfs), 0);

  assert_int_equal(init_builtin_run(&am, 6, bad), -EINVAL);
  assert_int_not_equal(statfs(TEST_MNT, &sfs), 0);

  /* The NSH form with a flag in the -o list, twice: the line must not
   * change when it runs
   */

  for (i = 0; i < 2; i++)
    {
      assert_int_equal(init_builtin_run(&am, 6, nshmnt), 0);
      assert_string_equal(nshmnt[4], "noexec,size=1");
      assert_int_equal(statfs(TEST_MNT, &sfs), 0);
      assert_int_equal(sfs.f_type, TMPFS_MAGIC);

      fd = open(TEST_MNT "/file", O_CREAT | O_WRONLY, 0755);
      assert_true(fd >= 0);
      close(fd);
      assert_int_equal(stat(TEST_MNT "/file", &st), 0);
      assert_int_equal(st.st_mode & S_IXUSR, 0);
      unlink(TEST_MNT "/file");

      assert_int_equal(init_builtin_run(&am, 2, umnt), 0);
    }

  assert_int_equal(init_builtin_run(&am, 5, nshbad), -EINVAL);
  assert_int_not_equal(statfs(TEST_MNT, &sfs), 0);

  /* A line in neither form fails and does not go to "sh -c" */

  assert_int_equal(init_builtin_run(&am, 3, shortline), -EINVAL);
  assert_int_not_equal(statfs(TEST_MNT, &sfs), 0);
#else
  skip();
#endif
}

/****************************************************************************
 * Name: test_nxinit_action_builtin_pmconfig
 *
 * Description:
 *   "pmconfig stay" raises the stay count of the state and "pmconfig
 *   relax" lowers it.  The optional fourth argument selects the domain.
 *   An unknown action, state or domain fails with -EINVAL.
 ****************************************************************************/

#if defined(CONFIG_BOARDCTL) && defined(CONFIG_PM)
static uint32_t pm_count(int domain, int state)
{
  struct boardioc_pm_ctrl_s ctrl;

  memset(&ctrl, 0, sizeof(ctrl));
  ctrl.action = BOARDIOC_PM_STAYCOUNT;
  ctrl.domain = domain;
  ctrl.state = state;
  boardctl(BOARDIOC_PM_CONTROL, (uintptr_t)&ctrl);
  return ctrl.count;
}
#endif

void test_nxinit_action_builtin_pmconfig(FAR void **state)
{
#if defined(CONFIG_BOARDCTL) && defined(CONFIG_PM)
  FAR char *stay[] =
    {
      "pmconfig", "stay", "normal", NULL
    };

  FAR char *staydom[] =
    {
      "pmconfig", "stay", "normal", "0", NULL
    };

  FAR char *relax[] =
    {
      "pmconfig", "relax", "normal", NULL
    };

  FAR char *relaxdom[] =
    {
      "pmconfig", "relax", "normal", "0", NULL
    };

  FAR char *badaction[] =
    {
      "pmconfig", "bogus", "normal", NULL
    };

  FAR char *badstate[] =
    {
      "pmconfig", "stay", "bogus", NULL
    };

  char domain[16];
  FAR char *baddomain[] =
    {
      "pmconfig", "stay", "normal", domain, NULL
    };

  FAR char *badnum[] =
    {
      "pmconfig", "stay", "normal", "1x", NULL
    };

#if CONFIG_PM_NDOMAINS > 1
  FAR char *staydom1[] =
    {
      "pmconfig", "stay", "normal", "1", NULL
    };

  FAR char *relaxdom1[] =
    {
      "pmconfig", "relax", "normal", "1", NULL
    };

  uint32_t count1;
#endif

  struct action_manager_s am;
  uint32_t count;

  snprintf(domain, sizeof(domain), "%d", CONFIG_PM_NDOMAINS);

  action_manager_init(&am);

  count = pm_count(0, PM_NORMAL);
  assert_int_equal(init_builtin_run(&am, 3, stay), 0);
  assert_int_equal(pm_count(0, PM_NORMAL), count + 1);
  assert_int_equal(init_builtin_run(&am, 4, staydom), 0);
  assert_int_equal(pm_count(0, PM_NORMAL), count + 2);
  assert_int_equal(init_builtin_run(&am, 4, relaxdom), 0);
  assert_int_equal(pm_count(0, PM_NORMAL), count + 1);
  assert_int_equal(init_builtin_run(&am, 3, relax), 0);
  assert_int_equal(pm_count(0, PM_NORMAL), count);

  assert_int_equal(init_builtin_run(&am, 3, badaction), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, badstate), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 4, baddomain), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 4, badnum), -EINVAL);
  assert_int_equal(pm_count(0, PM_NORMAL), count);

#if CONFIG_PM_NDOMAINS > 1
  count1 = pm_count(1, PM_NORMAL);
  assert_int_equal(init_builtin_run(&am, 4, staydom1), 0);
  assert_int_equal(pm_count(1, PM_NORMAL), count1 + 1);
  assert_int_equal(pm_count(0, PM_NORMAL), count);
  assert_int_equal(init_builtin_run(&am, 4, relaxdom1), 0);
  assert_int_equal(pm_count(1, PM_NORMAL), count1);
  assert_int_equal(pm_count(0, PM_NORMAL), count);
#endif

  action_manager_free_all(&am);
#else
  skip();
#endif
}

#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_FS_TMPFS)

/* Create the file of the "late" case of test_nxinit_action_builtin_wait
 * while the test is blocked in "wait".
 */

static void *wait_create_late_file(FAR void *arg)
{
  int fd;

  UNUSED(arg);
  usleep(200 * 1000);
  fd = open(TEST_MNT "/wait_late", O_CREAT | O_WRONLY, 0644);
  if (fd >= 0)
    {
      close(fd);
    }

  return NULL;
}

#endif

/****************************************************************************
 * Name: test_nxinit_action_builtin_wait
 *
 * Description:
 *   "wait" polls for the file and returns when it exists.  A missing
 *   file only warns and returns 0 once the optional timeout (seconds,
 *   default 5) is reached, and a bad timeout fails with -EINVAL.
 ****************************************************************************/

void test_nxinit_action_builtin_wait(FAR void **state)
{
#if !defined(CONFIG_DISABLE_MOUNTPOINT) && defined(CONFIG_FS_TMPFS)
  FAR char *mnt[] =
    {
      "mount", "tmpfs", "none", TEST_MNT, NULL
    };

  FAR char *umnt[] =
    {
      "umount", TEST_MNT, NULL
    };

  FAR char *found[] =
    {
      "wait", TEST_MNT "/wait_file", NULL
    };

  FAR char *late[] =
    {
      "wait", TEST_MNT "/wait_late", NULL
    };

  FAR char *badnum[] =
    {
      "wait", TEST_MNT "/no_such_file", "bogus", NULL
    };

  FAR char *negative[] =
    {
      "wait", TEST_MNT "/no_such_file", "-1", NULL
    };

  FAR char *frac[] =
    {
      "wait", TEST_MNT "/no_such_file", "0.5", NULL
    };

  FAR char *exponent[] =
    {
      "wait", TEST_MNT "/no_such_file", "1e3", NULL
    };

  FAR char *empty[] =
    {
      "wait", TEST_MNT "/no_such_file", "", NULL
    };

  FAR char *overflow[] =
    {
      "wait", TEST_MNT "/no_such_file", "99999999999999999999", NULL
    };

  FAR char *twohundred[] =
    {
      "wait", TEST_MNT "/no_such_file", "200", NULL
    };

  FAR char *twothousand[] =
    {
      "wait", TEST_MNT "/no_such_file", "2000", NULL
    };

  struct action_manager_s am;
  struct timespec start;
  struct timespec end;
  pthread_t tid;
  long waited;
  int fd;

  action_manager_init(&am);
  assert_int_equal(init_builtin_run(&am, 4, mnt), 0);

  /* The timeout is an integer number of milliseconds; anything else
   * fails right away.
   */

  assert_int_equal(init_builtin_run(&am, 3, badnum), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, negative), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, frac), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, exponent), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, empty), -EINVAL);
  assert_int_equal(init_builtin_run(&am, 3, overflow), -EINVAL);

  /* A missing file waits for the timeout, then warns and returns 0 */

  clock_gettime(CLOCK_MONOTONIC, &start);
  assert_int_equal(init_builtin_run(&am, 3, twohundred), 0);
  clock_gettime(CLOCK_MONOTONIC, &end);
  waited = (end.tv_sec - start.tv_sec) * 1000 +
           (end.tv_nsec - start.tv_nsec) / 1000000;
  assert_true(waited >= 150 && waited < 1200);

  clock_gettime(CLOCK_MONOTONIC, &start);
  assert_int_equal(init_builtin_run(&am, 3, twothousand), 0);
  clock_gettime(CLOCK_MONOTONIC, &end);
  waited = (end.tv_sec - start.tv_sec) * 1000 +
           (end.tv_nsec - start.tv_nsec) / 1000000;
  assert_true(waited >= 1900 && waited < 3200);

  /* A file that shows up while waiting ends the wait */

  clock_gettime(CLOCK_MONOTONIC, &start);
  assert_int_equal(pthread_create(&tid, NULL, wait_create_late_file,
                                  NULL), 0);
  assert_int_equal(init_builtin_run(&am, 2, late), 0);
  assert_int_equal(pthread_join(tid, NULL), 0);
  clock_gettime(CLOCK_MONOTONIC, &end);
  waited = (end.tv_sec - start.tv_sec) * 1000 +
           (end.tv_nsec - start.tv_nsec) / 1000000;
  assert_true(waited >= 150 && waited < 3000);
  assert_int_equal(unlink(TEST_MNT "/wait_late"), 0);

  /* An existing file returns 0 right away */

  fd = open(TEST_MNT "/wait_file", O_CREAT | O_WRONLY, 0644);
  assert_true(fd >= 0);
  close(fd);
  clock_gettime(CLOCK_MONOTONIC, &start);
  assert_int_equal(init_builtin_run(&am, 2, found), 0);
  clock_gettime(CLOCK_MONOTONIC, &end);
  waited = (end.tv_sec - start.tv_sec) * 1000 +
           (end.tv_nsec - start.tv_nsec) / 1000000;
  assert_true(waited < 1000);
  assert_int_equal(unlink(TEST_MNT "/wait_file"), 0);

  assert_int_equal(init_builtin_run(&am, 2, umnt), 0);
  action_manager_free_all(&am);
#else
  skip();
#endif
}
