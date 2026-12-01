/****************************************************************************
 * apps/testing/fs/procfs/procfs_main.c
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

/* Entries of the procfs file system mounted at /proc.
 *
 * Cases for /proc/backtrace, when CONFIG_LIBC_BACKTRACE_DEPTH > 0:
 *   bt_exist   stat() finds the entry
 *   bt_stat    stat() gives a writable regular file
 *   bt_dump    open(O_WRONLY) and a write of "dump" return 4
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PROCFS_BACKTRACE "/proc/backtrace"

/* /proc/backtrace must exist when the kernel has a backtrace pool */

#if defined(CONFIG_LIBC_BACKTRACE_DEPTH) && CONFIG_LIBC_BACKTRACE_DEPTH > 0 && \
    !defined(CONFIG_FS_PROCFS_EXCLUDE_BACKTRACE)
#  define PROCFS_HAVE_BACKTRACE
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct procfs_test_s
{
  int pass;
  int fail;
  int skip;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

#ifdef PROCFS_HAVE_BACKTRACE
static void procfs_result(FAR struct procfs_test_s *t, FAR const char *name,
                          bool ok, int errcode)
{
  if (ok)
    {
      t->pass++;
      printf("procfstest: PASS %s\n", name);
    }
  else
    {
      t->fail++;
      printf("procfstest: FAIL %s: errno %d\n", name, errcode);
    }
}

static void procfs_backtrace(FAR struct procfs_test_s *t)
{
  struct stat st;
  ssize_t nwritten;
  int errcode;
  bool ok;
  int fd;

  if (stat(PROCFS_BACKTRACE, &st) < 0)
    {
      procfs_result(t, "bt_exist", false, errno);
      return;
    }

  procfs_result(t, "bt_exist", true, 0);

  ok = S_ISREG(st.st_mode) && (st.st_mode & S_IWUSR) != 0;
  procfs_result(t, "bt_stat", ok, 0);

  fd = open(PROCFS_BACKTRACE, O_WRONLY);
  if (fd < 0)
    {
      procfs_result(t, "bt_dump", false, errno);
      return;
    }

  nwritten = write(fd, "dump", 4);
  errcode = nwritten < 0 ? errno : 0;
  close(fd);
  procfs_result(t, "bt_dump", nwritten == 4, errcode);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct procfs_test_s t;

  memset(&t, 0, sizeof(t));

#ifdef PROCFS_HAVE_BACKTRACE
  procfs_backtrace(&t);
#else
  t.skip++;
  printf("procfstest: SKIP %s: not enabled\n", PROCFS_BACKTRACE);
#endif

  printf("procfstest: DONE pass %d fail %d skip %d\n",
         t.pass, t.fail, t.skip);
  return t.fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
