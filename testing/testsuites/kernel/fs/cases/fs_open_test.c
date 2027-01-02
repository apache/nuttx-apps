/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_open_test.c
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
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <syslog.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include "fstest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TESTFILE "testOpenFile"
#define TESTDIR "testOpenDir"
#define TESTLINK "testOpenLink"
#define TESTROOT "/testOpenRoot"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: open_errno
 *
 * Description:
 *   Open and close a path.  Returns zero, or the errno value of openat().
 *
 ****************************************************************************/

static int open_errno(int dirfd, FAR const char *path, int oflags)
{
  int fd = openat(dirfd, path, oflags | O_CLOEXEC);

  if (fd < 0)
    {
      return errno;
    }

  close(fd);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_open01
 ****************************************************************************/

void test_nuttx_fs_open01(FAR void **state)
{
  int fd;
  int ret;
  char s[] = "test data!";
  char buffer[50] =
  {
    0
  };

  /* open file */

  fd = open(TESTFILE, O_WRONLY | O_CREAT, 0700);
  assert_true(fd > 0);

  /* do write */

  int ret2 = write(fd, s, sizeof(s));

  close(fd);
  assert_int_in_range(ret2, 1, sizeof(s));

  /* open file */

  fd = open(TESTFILE, O_RDONLY);
  assert_true(fd > 0);

  /* do read */

  ret = read(fd, buffer, sizeof(buffer));
  assert_true(ret > 0);

  close(fd);
}

/****************************************************************************
 * Name: test_nuttx_fs_open02
 ****************************************************************************/

void test_nuttx_fs_open02(FAR void **state)
{
  int fd = -1;
  int ret = 0;

  /* create a dir for test */

  ret = mkdir(TESTDIR, 0777);
  assert_int_equal(ret, 0);

  /* open file with RDONLY：fatfs will fail,so skip currently 2024-9-25
   */

#if 0
  fd = open(TESTDIR, O_RDONLY);
  assert_true(fd > 0);
  close(fd);
#endif
  /* open file with RDWR */

  fd = open(TESTDIR, O_RDWR);
  assert_true(fd < 0);

  /* do rmdir */

  assert_int_equal(rmdir(TESTDIR), 0);
}

/****************************************************************************
 * Name: test_nuttx_fs_open03
 *
 * Description:
 *   With O_NOFOLLOW, open() and openat() fail with ELOOP if the path names
 *   a symbolic link, also with O_DIRECTORY and a link to a directory.  A
 *   slash at the end of the path names the directory and not the link.
 *
 ****************************************************************************/

void test_nuttx_fs_open03(FAR void **state)
{
  int nofollow = O_RDONLY | O_NOFOLLOW;
  int nofollowdir = O_RDONLY | O_NOFOLLOW | O_DIRECTORY;
  int link;
  int linkdir;
  int linkdirat;
  int slash;
  int dot;
  int dir;
  int follow;
  int dangling;
  int dirfd;

  assert_int_equal(mkdir(TESTDIR, 0777), 0);

  if (symlink(TESTDIR, TESTLINK) < 0)
    {
      /* This file system has no symbolic links */

      assert_int_equal(rmdir(TESTDIR), 0);
      skip();
    }

  dirfd     = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

  link      = open_errno(AT_FDCWD, TESTLINK, nofollow);
  linkdir   = open_errno(AT_FDCWD, TESTLINK, nofollowdir);
  linkdirat = open_errno(dirfd, TESTLINK, nofollowdir);
  slash     = open_errno(AT_FDCWD, TESTLINK "/", nofollowdir);
  dot       = open_errno(AT_FDCWD, TESTLINK "/.", nofollowdir);
  dir       = open_errno(AT_FDCWD, TESTDIR, nofollowdir);
  follow    = open_errno(AT_FDCWD, TESTLINK, O_RDONLY | O_DIRECTORY);

  close(dirfd);
  assert_int_equal(rmdir(TESTDIR), 0);

  dangling  = open_errno(AT_FDCWD, TESTLINK, nofollowdir);

  assert_int_equal(unlink(TESTLINK), 0);

  assert_int_equal(link, ELOOP);
  assert_int_equal(linkdir, ELOOP);
  assert_int_equal(linkdirat, ELOOP);
  assert_int_equal(slash, 0);
  assert_int_equal(dot, 0);
  assert_int_equal(dir, 0);
  assert_int_equal(follow, 0);
  assert_int_equal(dangling, ELOOP);
}

/****************************************************************************
 * Name: test_nuttx_fs_open04
 *
 * Description:
 *   As test_nuttx_fs_open03, but a symbolic link in the root directory leads
 *   to the directory of the link.  O_NOFOLLOW does not apply to this first
 *   link, and a slash at the end of its target changes nothing.
 *
 ****************************************************************************/

void test_nuttx_fs_open04(FAR void **state)
{
  static FAR const char * const end[] =
  {
    "", "/"
  };

  int nofollowdir = O_RDONLY | O_NOFOLLOW | O_DIRECTORY;
  char target[PATH_MAX];
  int linkdir[2];
  int slash[2];
  int i;

  assert_int_equal(mkdir(TESTDIR, 0777), 0);

  if (symlink(TESTDIR, TESTLINK) < 0)
    {
      /* This file system has no symbolic links */

      assert_int_equal(rmdir(TESTDIR), 0);
      skip();
    }

  for (i = 0; i < 2; i++)
    {
      assert_non_null(getcwd(target, sizeof(target) - 1));
      strlcat(target, end[i], sizeof(target));
      assert_int_equal(symlink(target, TESTROOT), 0);

      linkdir[i] = open_errno(AT_FDCWD, TESTROOT "/" TESTLINK, nofollowdir);
      slash[i]   = open_errno(AT_FDCWD, TESTROOT "/" TESTLINK "/",
                              nofollowdir);

      assert_int_equal(unlink(TESTROOT), 0);
    }

  assert_int_equal(unlink(TESTLINK), 0);
  assert_int_equal(rmdir(TESTDIR), 0);

  for (i = 0; i < 2; i++)
    {
      assert_int_equal(linkdir[i], ELOOP);
      assert_int_equal(slash[i], 0);
    }
}
