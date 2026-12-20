/****************************************************************************
 * apps/testing/fs/unlinkdir/unlinkdir_main.c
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

#define UNLINKDIR_TMPFS "/unlinkdir.tmpfs"

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct unlinkdir_s
{
  FAR const char *base;
  int pass;
  int fail;
  int skip;
};

enum unlinkdir_type_e
{
  TEST_EMPTY,
  TEST_NONEMPTY,
  TEST_FILE,
  TEST_MISSING
};

struct unlinkdir_case_s
{
  FAR const char *name;
  enum unlinkdir_type_e type;
  CODE int (*op)(FAR const char *path);
  int errcode;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const struct unlinkdir_case_s g_cases[] =
{
  { "unlink-empty",    TEST_EMPTY,    unlink, EISDIR },
  { "unlink-nonempty", TEST_NONEMPTY, unlink, EISDIR },
  { "rmdir-empty",     TEST_EMPTY,    rmdir,  0 },
  { "rmdir-file",      TEST_FILE,     rmdir,  ENOTDIR },
  { "unlink-file",     TEST_FILE,     unlink, 0 },
  { "unlink-missing",  TEST_MISSING,  unlink, ENOENT },
  { "remove-dir",      TEST_EMPTY,    remove, 0 },
  { "remove-file",     TEST_FILE,     remove, 0 }
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void unlinkdir_fail(FAR struct unlinkdir_s *t, FAR const char *name,
                           FAR const char *step, int ret, int errcode)
{
  t->fail++;
  printf("unlinkdir: FAIL %s %s: %s ret %d errno %d\n",
         t->base, name, step, ret, errcode);
}

static void unlinkdir_case(FAR struct unlinkdir_s *t, FAR const char *path,
                           FAR const struct unlinkdir_case_s *test)
{
  char child[PATH_MAX + 2];
  FAR const char *file = NULL;
  FAR const char *step;
  struct stat st;
  bool dir = false;
  int errcode;
  int ret;

  if (test->type == TEST_EMPTY || test->type == TEST_NONEMPTY)
    {
      step = "mkdir";
      ret = mkdir(path, 0777);
      if (ret < 0)
        {
          goto out;
        }

      dir = true;
    }

  if (test->type == TEST_FILE || test->type == TEST_NONEMPTY)
    {
      if (dir)
        {
          snprintf(child, sizeof(child), "%s/f", path);
        }

      step = "open";
      ret = open(dir ? child : path, O_WRONLY | O_CREAT | O_EXCL, 0666);
      if (ret < 0)
        {
          goto out;
        }

      file = dir ? child : path;
      step = "close";
      ret = close(ret);
      if (ret < 0)
        {
          goto out;
        }
    }

  step = "operation";
  errno = 0;
  ret = test->op(path);
  if (ret != (test->errcode == 0 ? 0 : -1) ||
      (test->errcode != 0 && errno != test->errcode))
    {
      goto out;
    }

  /* A rejected operation must leave the original entry intact. */

  step = "stat";
  errno = 0;
  ret = stat(path, &st);
  if (test->errcode == 0 || test->type == TEST_MISSING)
    {
      if (ret != -1 || errno != ENOENT)
        {
          goto out;
        }

      dir = false;
      file = NULL;
    }
  else if (ret != 0 || (dir ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode)))
    {
      goto out;
    }

  if (test->type == TEST_NONEMPTY)
    {
      step = "stat child";
      errno = 0;
      ret = stat(file, &st);
      if (ret != 0 || !S_ISREG(st.st_mode))
        {
          goto out;
        }

      step = "rmdir nonempty";
      errno = 0;
      ret = rmdir(path);
      if (ret != -1 || errno != ENOTEMPTY)
        {
          goto out;
        }
    }

  step = NULL;

out:

  /* Always try to clean up, preserving the first failure. */

  errcode = errno;
  if (file != NULL && unlink(file) < 0 && step == NULL)
    {
      step = "cleanup unlink";
      ret = -1;
      errcode = errno;
    }

  if (dir && rmdir(path) < 0 && step == NULL)
    {
      step = "cleanup rmdir";
      ret = -1;
      errcode = errno;
    }

  if (step != NULL)
    {
      unlinkdir_fail(t, test->name, step, ret, errcode);
    }
  else
    {
      t->pass++;
      printf("unlinkdir: PASS %s %s\n", t->base, test->name);
    }
}

static void unlinkdir_fs(FAR struct unlinkdir_s *t, FAR const char *base)
{
  char path[PATH_MAX];
  size_t i;
  int len;

  t->base = base;
  if (*base == '\0')
    {
      unlinkdir_fail(t, "prepare", "path", -1, ENOENT);
      return;
    }

  /* Use an 8.3 name and reserve room for each case and its child. */

  len = snprintf(path, sizeof(path), "%s/%x.ud", base,
                 (unsigned int)getpid());
  if (len < 0 || (size_t)len + sizeof("/a/f") > sizeof(path))
    {
      unlinkdir_fail(t, "prepare", "path", len, ENAMETOOLONG);
      return;
    }

  if (mkdir(path, 0777) < 0)
    {
      unlinkdir_fail(t, "prepare", "mkdir", -1, errno);
      return;
    }

  path[len] = '/';
  path[len + 2] = '\0';
  for (i = 0; i < sizeof(g_cases) / sizeof(g_cases[0]); i++)
    {
      path[len + 1] = 'a' + i;
      unlinkdir_case(t, path, &g_cases[i]);
    }

  path[len] = '\0';
  if (rmdir(path) < 0)
    {
      unlinkdir_fail(t, "cleanup", "rmdir", -1, errno);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct unlinkdir_s t =
  {
    0
  };

  int i;

  if (argc == 1)
    {
      if (mount(NULL, UNLINKDIR_TMPFS, "tmpfs", 0, NULL) < 0)
        {
          if (errno == ENODEV || errno == ENOSYS)
            {
              t.skip++;
              printf("unlinkdir: SKIP %s: mount tmpfs errno %d\n",
                     UNLINKDIR_TMPFS, errno);
            }
          else
            {
              t.base = UNLINKDIR_TMPFS;
              unlinkdir_fail(&t, "prepare", "mount", -1, errno);
            }
        }
      else
        {
          unlinkdir_fs(&t, UNLINKDIR_TMPFS);
          if (umount(UNLINKDIR_TMPFS) < 0)
            {
              unlinkdir_fail(&t, "cleanup", "umount", -1, errno);
            }
        }
    }

  for (i = 1; i < argc; i++)
    {
      unlinkdir_fs(&t, argv[i]);
    }

  printf("unlinkdir: DONE pass %d fail %d skip %d\n",
         t.pass, t.fail, t.skip);
  return t.fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
