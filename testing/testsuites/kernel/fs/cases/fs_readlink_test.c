/****************************************************************************
 * apps/testing/testsuites/kernel/fs/cases/fs_readlink_test.c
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
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <syslog.h>
#include <stdint.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>
#include "fstest.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_FILE "readlink_test_file"
#define PATH_MAX_SIZE 64

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_nuttx_fs_readlink01
 ****************************************************************************/

void test_nuttx_fs_readlink01(FAR void **state)
{
  int ret;
  int fd;
  int fd2;
  struct fs_testsuites_state_s *test_state;

  test_state = (struct fs_testsuites_state_s *)*state;

  /* test symlink */

  char path[PATH_MAX_SIZE] =
  {
    0
  };

  char buf[PATH_MAX_SIZE] =
  {
    0
  };

  char link_path[PATH_MAX_SIZE] =
  {
    0
  };

  /* creat file */

  fd = creat(TEST_FILE, 0700);
  assert_true(fd > 0);
  test_state->fd1 = fd;

  getcwd(path, sizeof(path));
  strcat(path, "/");
  strcat(path, TEST_FILE);

  getcwd(link_path, sizeof(link_path));
  strcat(link_path, "/file_link");

  /* creating a soft connection.
   * Use a relative target so the symlink resolves correctly on filesystems
   * that only support relative symlink targets (e.g. NuttX tmpfs rejects
   * absolute targets with -ENOTSUP in tmpfs_find_object_from()).  The
   * symlink is created in the same directory as the target file, so the
   * relative name TEST_FILE resolves to the same inode as the absolute
   * "path" on any filesystem that honors symlinks.
   */

  unlink(link_path);
  ret = symlink(TEST_FILE, link_path);
  if (ret != 0 && (errno == ENOSYS || errno == EPERM))
    {
      syslog(LOG_INFO,
             "symlink not supported on this filesystem, skip\n");
      close(fd);
      test_state->fd1 = -1;
      unlink(path);
      return;
    }

  assert_int_equal(ret, 0);

  /* read link */

  ret = readlink(link_path, buf, PATH_MAX_SIZE);
  assert_true(ret > 0);

  /* verify symlink works by accessing target through it */

  fd2 = open(link_path, O_RDONLY);
  assert_true(fd2 >= 0);
  close(fd2);

  /* delete test files */

  unlink(link_path);
  unlink(TEST_FILE);
  close(fd);
  test_state->fd1 = -1;
}
