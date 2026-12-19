/****************************************************************************
 * apps/testing/fs/opencreat/opencreat_main.c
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

#include <sys/mount.h>
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define OPENCREAT_TMPFS "/opencreat.tmpfs"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct opencreat_s
{
  int pass;
  int fail;
  int skip;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void opencreat_check(FAR struct opencreat_s *t, FAR const char *path,
                            FAR const char *name, bool ok, int errcode)
{
  if (ok)
    {
      t->pass++;
      printf("opencreat: PASS %s %s\n", path, name);
    }
  else
    {
      t->fail++;
      printf("opencreat: FAIL %s %s: errno %d\n", path, name, errcode);
    }
}

/* Check both the return value and the error from this open. */

static void opencreat_error(FAR struct opencreat_s *t, FAR const char *path,
                            FAR const char *name, int flags, int expected)
{
  int fd;

  errno = 0;
  fd = open(path, flags, 0666);
  opencreat_check(t, path, name, fd < 0 && errno == expected,
                  fd < 0 ? errno : 0);
  if (fd >= 0)
    {
      close(fd);
    }
}

static void opencreat_dir(FAR struct opencreat_s *t, FAR const char *path)
{
  struct stat st;
  bool ok;
  int fd;

  errno = 0;
  fd = open(path, O_RDONLY);
  ok = fd >= 0 && fstat(fd, &st) == 0 && S_ISDIR(st.st_mode);
  opencreat_check(t, path, "readonly", ok, errno);
  if (fd >= 0)
    {
      close(fd);
    }

  fd = open(path, O_RDONLY | O_DIRECTORY);
  opencreat_check(t, path, "odir", fd >= 0, errno);
  if (fd >= 0)
    {
      close(fd);
    }

  opencreat_error(t, path, "rd-creat", O_RDONLY | O_CREAT, EISDIR);
  opencreat_error(t, path, "rd-excl", O_RDONLY | O_CREAT | O_EXCL, EEXIST);
  opencreat_error(t, path, "wr-creat", O_WRONLY | O_CREAT, EISDIR);
  opencreat_error(t, path, "wr-excl", O_WRONLY | O_CREAT | O_EXCL, EEXIST);
}

static void opencreat_file(FAR struct opencreat_s *t, FAR const char *path)
{
  struct stat st;
  bool ok;
  int fd;

  /* Verify that a read-only create leaves a regular file at the path
   * before using it for the two existing-file cases.
   */

  fd = open(path, O_RDONLY | O_CREAT, 0666);
  if (fd < 0)
    {
      opencreat_check(t, path, "new-file", false, errno);
      return;
    }

  close(fd);
  errno = 0;
  ok = stat(path, &st) == 0 && S_ISREG(st.st_mode);
  opencreat_check(t, path, "new-file", ok, errno);
  if (ok)
    {
      fd = open(path, O_RDONLY | O_CREAT, 0666);
      opencreat_check(t, path, "file-creat", fd >= 0, errno);
      if (fd >= 0)
        {
          close(fd);
        }

      opencreat_error(t, path, "file-excl", O_RDONLY | O_CREAT | O_EXCL,
                      EEXIST);
    }

  if (unlink(path) < 0)
    {
      opencreat_check(t, path, "unlink", false, errno);
    }
}

static void opencreat_fs(FAR struct opencreat_s *t, FAR const char *base)
{
  char work[PATH_MAX - 2];
  char path[PATH_MAX];
  int len;

  if (base[0] == '\0')
    {
      opencreat_check(t, base, "path", false, EINVAL);
      return;
    }

  /* Reserve space for "/d" or "/f" and keep the name short for FAT. */

  len = snprintf(work, sizeof(work), "%s/oc%d", base, (int)getpid());
  if (len < 0 || (size_t)len >= sizeof(work))
    {
      opencreat_check(t, base, "path", false, ENAMETOOLONG);
      return;
    }

  if (mkdir(work, 0700) < 0)
    {
      opencreat_check(t, work, "mkdir", false, errno);
      return;
    }

  snprintf(path, sizeof(path), "%s/d", work);
  if (mkdir(path, 0777) == 0)
    {
      opencreat_dir(t, path);
      if (rmdir(path) < 0)
        {
          opencreat_check(t, path, "rmdir", false, errno);
        }
    }
  else
    {
      opencreat_check(t, path, "mkdir", false, errno);
    }

  snprintf(path, sizeof(path), "%s/f", work);
  opencreat_file(t, path);

  if (rmdir(work) < 0)
    {
      opencreat_check(t, work, "rmdir", false, errno);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct opencreat_s t =
  {
    0
  };

  int i;

  if (argc < 2)
    {
      if (mount(NULL, OPENCREAT_TMPFS, "tmpfs", 0, NULL) < 0)
        {
          t.skip++;
          printf("opencreat: SKIP %s: mount tmpfs: errno %d\n",
                 OPENCREAT_TMPFS, errno);
        }
      else
        {
          opencreat_fs(&t, OPENCREAT_TMPFS);
          if (umount(OPENCREAT_TMPFS) < 0)
            {
              opencreat_check(&t, OPENCREAT_TMPFS, "umount", false, errno);
            }
        }
    }

  for (i = 1; i < argc; i++)
    {
      opencreat_fs(&t, argv[i]);
    }

  printf("opencreat: DONE pass %d fail %d skip %d\n", t.pass, t.fail,
         t.skip);
  return t.fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
