/****************************************************************************
 * apps/testing/fs/procfd/procfd_main.c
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

/* A test of the /proc/<pid>/fd directory:
 *
 * - list       /proc/self/fd lists exactly the open descriptors (fcntl()
 *              with F_GETFD on each number is the reference), the descriptor
 *              of the listing itself too. The names are decimal numbers.
 * - stat       stat() of /proc/self/fd/<n> gives a link (S_IFLNK). The
 *              access mode bits of the owner show the access mode of the
 *              descriptor: r-x for O_RDONLY, -wx for O_WRONLY and rwx for
 *              O_RDWR. The entry of a closed descriptor gives ENOENT.
 * - closefrom  A closefrom() that reads /proc/<pid>/fd closes each
 *              descriptor from 3 up with one close() call each: after it
 *              no descriptor from 3 up is open.
 *
 * The case closefrom runs last: it closes every descriptor from 3 up.
 * Without arguments the test runs all cases. With arguments it runs the
 * cases that are named.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/stat.h>
#include <sys/types.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME         "procfd"
#define PROCFD_MAXFD 256

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct procfd_s
{
  int pass;
  int fail;
  int skip;
  int bad;        /* The failed checks of the case that runs */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void bad(FAR struct procfd_s *t, FAR const char *msg, int a, int b)
{
  printf("  check: %s (%d, %d)\n", msg, a, b);
  t->bad++;
}

static void verdict(FAR struct procfd_s *t, FAR const char *name)
{
  if (t->bad == 0)
    {
      printf(NAME ": PASS %s\n", name);
      t->pass++;
    }
  else
    {
      printf(NAME ": FAIL %s: %d checks\n", name, t->bad);
      t->fail++;
    }

  t->bad = 0;
}

/* Put the descriptors of a /proc/.../fd directory in set. Returns the
 * number of entries, or -1 with errno. *dfd is the descriptor of the
 * listing itself.
 */

static int listfd(FAR struct procfd_s *t, FAR const char *dir,
                  FAR unsigned char *set, FAR int *dfd)
{
  FAR struct dirent *d;
  FAR DIR *dp;
  int n = 0;

  memset(set, 0, PROCFD_MAXFD);
  dp = opendir(dir);
  if (dp == NULL)
    {
      return -1;
    }

  *dfd = dirfd(dp);
  while ((d = readdir(dp)) != NULL)
    {
      FAR char *end;
      long v;

      if (strcmp(d->d_name, ".") == 0 || strcmp(d->d_name, "..") == 0)
        {
          continue;
        }

      v = strtol(d->d_name, &end, 10);
      if (end == d->d_name || *end != '\0' || v < 0)
        {
          bad(t, "an entry is not a number", 0, 0);
          continue;
        }

      if (v < PROCFD_MAXFD)
        {
          set[v] = 1;
        }

      n++;
    }

  closedir(dp);
  return n;
}

static void case_list(FAR struct procfd_s *t)
{
  FAR unsigned char *set;
  int dfd = -1;
  int n;
  int i;

  set = malloc(PROCFD_MAXFD);
  if (set == NULL)
    {
      bad(t, "out of memory", 0, 0);
      return;
    }

  if (dup2(1, 37) < 0 || dup2(1, 120) < 0 || dup2(1, 45) < 0)
    {
      bad(t, "dup2() failed, errno", errno, 0);
    }

  close(45);
  n = listfd(t, "/proc/self/fd", set, &dfd);
  if (n < 0)
    {
      bad(t, "opendir(/proc/self/fd) failed, errno", errno, 0);
    }
  else
    {
      for (i = 0; i < PROCFD_MAXFD; i++)
        {
          bool isopen = fcntl(i, F_GETFD) >= 0 || i == dfd;

          if (isopen != (bool)set[i])
            {
              bad(t, "fd: open, listed", i, isopen * 10 + set[i]);
            }
        }

      if (dfd < 0 || dfd >= PROCFD_MAXFD || !set[dfd])
        {
          bad(t, "the fd of the listing is not listed", dfd, 0);
        }

      if (!set[37] || !set[120] || set[45])
        {
          bad(t, "37 or 120 not listed, or 45 (closed) listed", set[37],
              set[120] * 10 + set[45]);
        }
    }

  close(37);
  close(120);
  free(set);
}

/* Check the type and the mode of the entry of fd that stat() gives */

static void modecheck(FAR struct procfd_s *t, int fd, mode_t want)
{
  struct stat st;
  char path[64];

  snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
  if (stat(path, &st) < 0)
    {
      bad(t, "stat() failed, errno", errno, 0);
    }
  else if (!S_ISLNK(st.st_mode) || (st.st_mode & S_IRWXU) != want)
    {
      bad(t, "stat() mode, want link and", st.st_mode, want);
    }
}

static void case_stat(FAR struct procfd_s *t)
{
  struct stat st;
  char path[64];
  int rfd;
  int wfd;
  int rwfd;
  int fd;

  rfd  = open("/dev/null", O_RDONLY | O_CLOEXEC);
  wfd  = open("/dev/null", O_WRONLY | O_CLOEXEC);
  rwfd = open("/dev/null", O_RDWR | O_CLOEXEC);
  if (rfd < 0 || wfd < 0 || rwfd < 0)
    {
      bad(t, "open(/dev/null) failed, errno", errno, 0);
    }
  else
    {
      modecheck(t, rfd, S_IRUSR | S_IXUSR);
      modecheck(t, wfd, S_IWUSR | S_IXUSR);
      modecheck(t, rwfd, S_IRWXU);
    }

  /* A closed descriptor: ENOENT */

  fd = dup(rfd);
  if (fd >= 0)
    {
      close(fd);
      snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
      if (stat(path, &st) >= 0 || errno != ENOENT)
        {
          bad(t, "stat() of a closed fd, errno (want ENOENT)", errno, 0);
        }
    }

  if (rfd >= 0)
    {
      close(rfd);
    }

  if (wfd >= 0)
    {
      close(wfd);
    }

  if (rwfd >= 0)
    {
      close(rwfd);
    }
}

/* A closefrom() without close_range(): list /proc/<pid>/fd and close each
 * descriptor from lowfd up, but the descriptor of the listing. Returns the
 * number of close() calls.
 */

static int closefrom_proc(int lowfd)
{
  FAR struct dirent *dent;
  FAR DIR *dirp;
  char fdpath[64];
  int ncalls = 0;

  snprintf(fdpath, sizeof(fdpath), "/proc/%d/fd", getpid());
  dirp = opendir(fdpath);
  if (dirp == NULL)
    {
      return -1;
    }

  while ((dent = readdir(dirp)) != NULL)
    {
      FAR char *endp;
      long fd = strtol(dent->d_name, &endp, 10);

      if (dent->d_name != endp && *endp == '\0' && fd >= lowfd &&
          fd < INT_MAX && fd != dirfd(dirp))
        {
          close(fd);
          ncalls++;
        }
    }

  closedir(dirp);
  return ncalls;
}

static void case_closefrom(FAR struct procfd_s *t)
{
  int left = 0;
  int n;
  int i;

  fflush(stdout);
  for (i = 0; i < 5; i++)
    {
      if (dup2(2, 10 + i * 7) < 0)
        {
          bad(t, "dup2() failed, errno", errno, 0);
        }
    }

  n = closefrom_proc(3);
  if (n < 0)
    {
      bad(t, "opendir(/proc/<pid>/fd) failed, errno", errno, 0);
      return;
    }

  for (i = 3; i < PROCFD_MAXFD; i++)
    {
      if (fcntl(i, F_GETFD) >= 0)
        {
          left++;
        }
    }

  if (n < 5 || left != 0)
    {
      bad(t, "close() calls (want 5 or more), descriptors left (want 0)",
          n, left);
    }
}

static bool want(int argc, FAR char *argv[], FAR const char *name)
{
  int i;

  if (argc <= 1)
    {
      return true;
    }

  for (i = 1; i < argc; i++)
    {
      if (strcmp(argv[i], name) == 0)
        {
          return true;
        }
    }

  return false;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct procfd_s t;

  memset(&t, 0, sizeof(t));
  if (want(argc, argv, "list"))
    {
      case_list(&t);
      verdict(&t, "list");
    }

  if (want(argc, argv, "stat"))
    {
      case_stat(&t);
      verdict(&t, "stat");
    }

  /* Last: it closes every descriptor from 3 up */

  if (want(argc, argv, "closefrom"))
    {
      case_closefrom(&t);
      verdict(&t, "closefrom");
    }

  printf(NAME ": %s, %d passed, %d failed, %d skipped\n",
         t.fail == 0 ? "PASS" : "FAIL", t.pass, t.fail, t.skip);
  return t.fail != 0;
}
