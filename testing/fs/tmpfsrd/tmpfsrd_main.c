/****************************************************************************
 * apps/testing/fs/tmpfsrd/tmpfsrd_main.c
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

/* A test of readdir() of a directory that changes while it is read.
 *
 * Each case makes a new directory with N names "fNNN" (every 5th name is a
 * directory, the others are files), opens it, and removes, renames or makes
 * names while the stream is open. A removal takes a name that the stream did
 * not return yet. POSIX says: a name that is added or removed after
 * opendir() or rewinddir() may or may not be returned. Every other name
 * is returned exactly once, and the end is a NULL return with errno
 * unchanged.
 *
 * Cases:
 *   unlinkunread  20 names; read 5; remove 10 names not read yet; read to
 *                 the end
 *   unlinkall     20 names; read 1; remove the 19 others; read to the end
 *   unlinkread    20 names; read 10; remove the 10 that were read; read to
 *                 the end (the other 10 names come once)
 *   churn         20 names; read 5; 15 times remove a name not read yet and
 *                 make a new one; read to the end
 *   rename        20 names; read 5; rename 5 names not read yet; read to
 *                 the end
 *   interleave    40 names; until the end read one name and remove one
 *                 name not read yet
 *   big           300 names; read 100; remove 150 names not read yet and
 *                 make 50; read to the end
 *   rewind        the change of unlinkunread, then rewinddir() and read
 *                 all: the names that are there, once each
 *   rewindfirst   20 names; make 5 before the first read; rewinddir(); read
 *                 all: all 25 names, once each
 *   seekdir       30 names; read 10; telldir(); read to the end (list 1);
 *                 seekdir(); read to the end (list 2): list 2 is list 1
 *   seekunlink    30 names; read 10; telldir(); remove 5 names not read
 *                 yet; seekdir(); read to the end: no name twice and no
 *                 name that never was in the directory
 *
 * A case fails when: a name comes two times; a name that never was in the
 * directory comes; a name that was there the whole time does not come;
 * d_ino of a name is not st_ino; d_type is not the type of the name (when
 * it is not DT_UNKNOWN); the end has an error (errno is not 0).
 *
 * The files are made in a new tmpfs, or in the directory that is given as
 * the argument.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME            "tmpfsrd"
#define TMPFSRD_TMPFS   "/tmpfsrd"
#define TMPFSRD_MAXE    512
#define TMPFSRD_NAMELEN 32
#define TMPFSRD_PATHLEN 192
#define TMPFSRD_DIRLEN  (TMPFSRD_PATHLEN + TMPFSRD_NAMELEN)

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct tmpfsrd_ent_s
{
  char  name[TMPFSRD_NAMELEN];
  bool  initial;   /* There at opendir() or rewinddir() */
  bool  removed;   /* Removed while the stream was open */
  bool  isdir;
  int   seen;      /* The number of times it was returned */
  ino_t ino;
};

struct tmpfsrd_s
{
  char top[TMPFSRD_PATHLEN];           /* The directory of the test */
  char dir[TMPFSRD_DIRLEN];            /* The directory of the case */
  FAR struct tmpfsrd_ent_s *ent;       /* All names of the case */
  FAR char (*list1)[TMPFSRD_NAMELEN];  /* The names of the first listing */
  int  ne;                             /* The number of entries in ent */
  int  pass;
  int  fail;
  int  other;      /* Names that never were in the directory */
  int  stale;      /* Removed names that came back */
  int  badino;
  int  badtype;
  int  enderr;
  char firstother[3 * TMPFSRD_NAMELEN + 1];
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void fatal(FAR const char *what, FAR const char *path)
{
  printf(NAME ": %s %s: %s\n", what, path, strerror(errno));
  exit(2);
}

static void entpath(FAR struct tmpfsrd_s *t, FAR char *buf, size_t size,
                    FAR const char *name)
{
  snprintf(buf, size, "%s/%s", t->dir, name);
}

static FAR struct tmpfsrd_ent_s *find(FAR struct tmpfsrd_s *t,
                                      FAR const char *name)
{
  int i;

  for (i = 0; i < t->ne; i++)
    {
      if (strcmp(t->ent[i].name, name) == 0)
        {
          return &t->ent[i];
        }
    }

  return NULL;
}

static void mk(FAR struct tmpfsrd_s *t, FAR const char *name, bool isdir,
               bool initial)
{
  FAR struct tmpfsrd_ent_s *e;
  struct stat st;
  char p[TMPFSRD_PATHLEN * 2];
  int fd;

  if (t->ne >= TMPFSRD_MAXE)
    {
      printf(NAME ": too many names\n");
      exit(2);
    }

  entpath(t, p, sizeof(p), name);
  if (isdir)
    {
      if (mkdir(p, 0755) < 0)
        {
          fatal("mkdir", p);
        }
    }
  else
    {
      fd = open(p, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
      if (fd < 0)
        {
          fatal("create", p);
        }

      close(fd);
    }

  if (stat(p, &st) < 0)
    {
      fatal("stat", p);
    }

  e = &t->ent[t->ne++];
  memset(e, 0, sizeof(*e));
  snprintf(e->name, sizeof(e->name), "%s", name);
  e->isdir   = isdir;
  e->initial = initial;
  e->ino     = st.st_ino;
}

static void rmname(FAR struct tmpfsrd_s *t, FAR struct tmpfsrd_ent_s *e)
{
  char p[TMPFSRD_PATHLEN * 2];
  int ret;

  entpath(t, p, sizeof(p), e->name);
  ret = e->isdir ? rmdir(p) : unlink(p);
  if (ret < 0)
    {
      fatal("remove", p);
    }

  e->removed = true;
}

static void renamename(FAR struct tmpfsrd_s *t,
                       FAR struct tmpfsrd_ent_s *e,
                       FAR const char *newname)
{
  FAR struct tmpfsrd_ent_s *n;
  char p[TMPFSRD_PATHLEN * 2];
  char q[TMPFSRD_PATHLEN * 2];

  if (t->ne >= TMPFSRD_MAXE)
    {
      printf(NAME ": too many names\n");
      exit(2);
    }

  entpath(t, p, sizeof(p), e->name);
  entpath(t, q, sizeof(q), newname);
  if (rename(p, q) < 0)
    {
      fatal("rename", p);
    }

  n  = &t->ent[t->ne++];
  *n = *e;
  snprintf(n->name, sizeof(n->name), "%s", newname);
  n->initial = false;
  n->removed = false;
  n->seen    = 0;
  e->removed = true;
}

static void setup(FAR struct tmpfsrd_s *t, FAR const char *cname, int n)
{
  char name[TMPFSRD_NAMELEN];
  int i;

  i = snprintf(t->dir, sizeof(t->dir), "%s/%s", t->top, cname);
  if (i < 0 || i >= sizeof(t->dir))
    {
      fatal("path", cname);
    }

  if (mkdir(t->dir, 0755) < 0)
    {
      fatal("mkdir", t->dir);
    }

  t->ne = 0;
  for (i = 0; i < n; i++)
    {
      snprintf(name, sizeof(name), "f%03d", i);
      mk(t, name, i % 5 == 4, true);
    }

  t->other        = 0;
  t->stale        = 0;
  t->badino       = 0;
  t->badtype      = 0;
  t->enderr       = 0;
  t->firstother[0] = '\0';
}

/* Remove every name that is still there, then the directory of the case */

static void cleanup(FAR struct tmpfsrd_s *t)
{
  int i;

  for (i = 0; i < t->ne; i++)
    {
      if (!t->ent[i].removed)
        {
          rmname(t, &t->ent[i]);
        }
    }

  if (rmdir(t->dir) < 0)
    {
      printf(NAME ": rmdir %s: %s\n", t->dir, strerror(errno));
    }
}

/* Start a new listing: every name that is there now is "initial" */

static void newlisting(FAR struct tmpfsrd_s *t)
{
  int i;

  for (i = 0; i < t->ne; i++)
    {
      t->ent[i].initial = !t->ent[i].removed;
      t->ent[i].seen    = 0;
    }
}

static void clearerrs(FAR struct tmpfsrd_s *t)
{
  t->other   = 0;
  t->stale   = 0;
  t->badino  = 0;
  t->badtype = 0;
  t->enderr  = 0;
}

static void hexname(FAR char *buf, size_t size, FAR const char *name)
{
  size_t len = 0;
  int i;

  buf[0] = '\0';
  for (i = 0; name[i] != '\0' && len + 4 < size; i++)
    {
      unsigned char c = (unsigned char)name[i];

      if (c >= 0x21 && c < 0x7f)
        {
          buf[len++] = c;
          buf[len]   = '\0';
        }
      else
        {
          len += snprintf(buf + len, size - len, "\\%02x", c);
        }
    }
}

/* Read one name (not "." or ".."). Returns true and its entry (NULL for an
 * other name), or false at the end of the stream.
 */

static bool rd(FAR struct tmpfsrd_s *t, FAR DIR *d,
               FAR char *out)
{
  FAR struct tmpfsrd_ent_s *e;
  FAR struct dirent *de;

  for (; ; )
    {
      errno = 0;
      de = readdir(d);
      if (de == NULL)
        {
          if (errno != 0)
            {
              printf("  end of listing with errno %d (%s)\n", errno,
                     strerror(errno));
              t->enderr++;
            }

          return false;
        }

      if (strcmp(de->d_name, ".") != 0 && strcmp(de->d_name, "..") != 0)
        {
          break;
        }
    }

  if (out != NULL)
    {
      snprintf(out, TMPFSRD_NAMELEN, "%.*s", TMPFSRD_NAMELEN - 1,
               de->d_name);
    }

  e = find(t, de->d_name);
  if (e == NULL)
    {
      if (t->other++ == 0)
        {
          hexname(t->firstother, sizeof(t->firstother), de->d_name);
        }

      return true;
    }

  e->seen++;
  if (e->removed)
    {
      t->stale++;
      return true;
    }

  if (de->d_ino != e->ino && t->badino++ < 3)
    {
      printf("  %s d_ino %" PRIu32 ", st_ino %" PRIu32 "\n", e->name,
             de->d_ino, e->ino);
    }

  if (de->d_type != DT_UNKNOWN &&
      de->d_type != (e->isdir ? DT_DIR : DT_REG) && t->badtype++ < 3)
    {
      printf("  %s d_type %d\n", e->name, de->d_type);
    }

  return true;
}

static void rdn(FAR struct tmpfsrd_s *t, FAR DIR *d, int n)
{
  int i;

  for (i = 0; i < n; i++)
    {
      if (!rd(t, d, NULL))
        {
          printf("  listing ended after %d of %d names\n", i, n);
          break;
        }
    }
}

static void rdall(FAR struct tmpfsrd_s *t, FAR DIR *d)
{
  while (rd(t, d, NULL))
    {
    }
}

/* The first name that is there and was not returned yet */

static FAR struct tmpfsrd_ent_s *unread(FAR struct tmpfsrd_s *t)
{
  int i;

  for (i = 0; i < t->ne; i++)
    {
      if (!t->ent[i].removed && t->ent[i].seen == 0)
        {
          return &t->ent[i];
        }
    }

  return NULL;
}

static void rmunread(FAR struct tmpfsrd_s *t, int n)
{
  FAR struct tmpfsrd_ent_s *e;
  int i;

  for (i = 0; i < n; i++)
    {
      e = unread(t);
      if (e == NULL)
        {
          printf(NAME ": no name left to remove\n");
          exit(2);
        }

      rmname(t, e);
    }
}

static FAR DIR *opendir_or_die(FAR struct tmpfsrd_s *t)
{
  FAR DIR *d = opendir(t->dir);

  if (d == NULL)
    {
      fatal("opendir", t->dir);
    }

  return d;
}

static void verdict(FAR struct tmpfsrd_s *t, FAR const char *cname)
{
  int dup = 0;
  int missing = 0;
  int i;

  for (i = 0; i < t->ne; i++)
    {
      FAR struct tmpfsrd_ent_s *e = &t->ent[i];

      if (e->seen > 1 && dup++ < 5)
        {
          printf("  %s came %d times\n", e->name, e->seen);
        }

      if (e->initial && !e->removed && e->seen == 0 && missing++ < 5)
        {
          printf("  %s (there the whole time) did not come\n", e->name);
        }
    }

  if (t->other > 0)
    {
      printf("  %d names that never were in the directory, the first "
             "\"%s\"\n", t->other, t->firstother);
    }

  if (dup || missing || t->other || t->badino || t->badtype || t->enderr)
    {
      printf(NAME ": FAIL %s: twice %d other %d missing %d ino %d "
             "type %d enderr %d\n", cname, dup, t->other, missing,
             t->badino, t->badtype, t->enderr);
      t->fail++;
    }
  else
    {
      printf(NAME ": PASS %s (%d names; removed names that came back: "
             "%d)\n", cname, t->ne, t->stale);
      t->pass++;
    }
}

static void case_unlinkunread(FAR struct tmpfsrd_s *t, bool dorewind)
{
  FAR DIR *d;

  setup(t, dorewind ? "rewind" : "unlinkunread", 20);
  d = opendir_or_die(t);
  rdn(t, d, 5);
  rmunread(t, 10);
  rdall(t, d);
  if (!dorewind)
    {
      verdict(t, "unlinkunread");
    }
  else
    {
      newlisting(t);
      clearerrs(t);
      rewinddir(d);
      rdall(t, d);
      verdict(t, "rewind");
    }

  closedir(d);
  cleanup(t);
}

static void case_unlinkall(FAR struct tmpfsrd_s *t)
{
  FAR DIR *d;

  setup(t, "unlinkall", 20);
  d = opendir_or_die(t);
  rdn(t, d, 1);
  rmunread(t, 19);
  rdall(t, d);
  verdict(t, "unlinkall");
  closedir(d);
  cleanup(t);
}

static void case_unlinkread(FAR struct tmpfsrd_s *t)
{
  FAR DIR *d;
  int i;

  setup(t, "unlinkread", 20);
  d = opendir_or_die(t);
  rdn(t, d, 10);
  for (i = 0; i < t->ne; i++)
    {
      if (t->ent[i].seen > 0 && !t->ent[i].removed)
        {
          rmname(t, &t->ent[i]);
        }
    }

  rdall(t, d);
  verdict(t, "unlinkread");
  closedir(d);
  cleanup(t);
}

static void case_churn(FAR struct tmpfsrd_s *t)
{
  char name[TMPFSRD_NAMELEN];
  FAR DIR *d;
  int i;

  setup(t, "churn", 20);
  d = opendir_or_die(t);
  rdn(t, d, 5);
  for (i = 0; i < 15; i++)
    {
      rmunread(t, 1);
      snprintf(name, sizeof(name), "n%03d", i);
      mk(t, name, i % 4 == 3, false);
    }

  rdall(t, d);
  verdict(t, "churn");
  closedir(d);
  cleanup(t);
}

static void case_rename(FAR struct tmpfsrd_s *t)
{
  char name[TMPFSRD_NAMELEN];
  FAR struct tmpfsrd_ent_s *e;
  FAR DIR *d;
  int i;

  setup(t, "rename", 20);
  d = opendir_or_die(t);
  rdn(t, d, 5);
  for (i = 0; i < 5; i++)
    {
      e = unread(t);
      if (e == NULL)
        {
          printf(NAME ": no name left to rename\n");
          exit(2);
        }

      snprintf(name, sizeof(name), "r%03d", i);
      renamename(t, e, name);
    }

  rdall(t, d);
  verdict(t, "rename");
  closedir(d);
  cleanup(t);
}

static void case_interleave(FAR struct tmpfsrd_s *t)
{
  FAR DIR *d;

  setup(t, "interleave", 40);
  d = opendir_or_die(t);
  while (rd(t, d, NULL))
    {
      if (unread(t) != NULL)
        {
          rmunread(t, 1);
        }
    }

  verdict(t, "interleave");
  closedir(d);
  cleanup(t);
}

static void case_big(FAR struct tmpfsrd_s *t)
{
  char name[TMPFSRD_NAMELEN];
  FAR DIR *d;
  int i;

  setup(t, "big", 300);
  d = opendir_or_die(t);
  rdn(t, d, 100);
  rmunread(t, 150);
  for (i = 0; i < 50; i++)
    {
      snprintf(name, sizeof(name), "n%03d", i);
      mk(t, name, false, false);
    }

  rdall(t, d);
  verdict(t, "big");
  closedir(d);
  cleanup(t);
}

static void case_rewindfirst(FAR struct tmpfsrd_s *t)
{
  char name[TMPFSRD_NAMELEN];
  FAR DIR *d;
  int i;

  setup(t, "rewindfirst", 20);
  d = opendir_or_die(t);
  for (i = 0; i < 5; i++)
    {
      snprintf(name, sizeof(name), "n%03d", i);
      mk(t, name, false, true);
    }

  rewinddir(d);
  rdall(t, d);
  verdict(t, "rewindfirst");
  closedir(d);
  cleanup(t);
}

static void case_seekdir(FAR struct tmpfsrd_s *t, bool change)
{
  char got[TMPFSRD_NAMELEN];
  FAR const char *cname = change ? "seekunlink" : "seekdir";
  FAR DIR *d;
  long loc;
  int n1 = 0;
  int n2 = 0;
  int bad = 0;
  int i;

  setup(t, cname, 30);
  d = opendir_or_die(t);
  rdn(t, d, 10);
  loc = telldir(d);
  if (!change)
    {
      while (n1 < TMPFSRD_MAXE && rd(t, d, t->list1[n1]))
        {
          n1++;
        }
    }
  else
    {
      rmunread(t, 5);
    }

  /* The second part is judged on its own: forget what was seen before */

  newlisting(t);
  seekdir(d, loc);
  while (rd(t, d, got))
    {
      if (!change && (n2 >= n1 || strcmp(got, t->list1[n2]) != 0))
        {
          if (bad++ < 3)
            {
              printf("  after seekdir: name %d is %s, list 1 has %s\n",
                     n2, got, n2 < n1 ? t->list1[n2] : "(end)");
            }
        }

      n2++;
    }

  if (!change && n2 != n1)
    {
      printf("  after seekdir: %d names, list 1 had %d\n", n2, n1);
      bad++;
    }

  /* Only "twice" and "other" (and the list) count here: which names follow
   * a change is not specified, and the names before loc are not read again.
   */

  for (i = 0; i < t->ne; i++)
    {
      t->ent[i].initial = false;
    }

  if (bad)
    {
      printf(NAME ": FAIL %s: list 2 is not list 1 (%d differences)\n",
             cname, bad);
      t->fail++;
    }
  else
    {
      verdict(t, cname);
    }

  closedir(d);
  cleanup(t);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR struct tmpfsrd_s *t;
  FAR const char *base = argc > 1 ? argv[1] : TMPFSRD_TMPFS;
  bool mounted = false;
  int ret = 2;

  t = calloc(1, sizeof(*t));
  if (t != NULL)
    {
      t->ent   = calloc(TMPFSRD_MAXE, sizeof(*t->ent));
      t->list1 = calloc(TMPFSRD_MAXE, TMPFSRD_NAMELEN);
    }

  if (t == NULL || t->ent == NULL || t->list1 == NULL)
    {
      printf(NAME ": out of memory\n");
      goto out;
    }

  if (argc <= 1)
    {
      if (mount(NULL, TMPFSRD_TMPFS, "tmpfs", 0, NULL) < 0)
        {
          printf(NAME ": mount %s: %s\n", TMPFSRD_TMPFS, strerror(errno));
          goto out;
        }

      mounted = true;
    }

  snprintf(t->top, sizeof(t->top), "%s/tr.%d", base, getpid());
  if (mkdir(t->top, 0755) < 0)
    {
      printf(NAME ": mkdir %s: %s\n", t->top, strerror(errno));
      goto out;
    }

  case_unlinkunread(t, false);
  case_unlinkall(t);
  case_unlinkread(t);
  case_churn(t);
  case_rename(t);
  case_interleave(t);
  case_big(t);
  case_unlinkunread(t, true);
  case_rewindfirst(t);
  case_seekdir(t, false);
  case_seekdir(t, true);
  rmdir(t->top);
  printf(NAME ": %s, %d passed, %d failed, 0 skipped\n",
         t->fail == 0 ? "PASS" : "FAIL", t->pass, t->fail);
  ret = t->fail != 0;

out:
  if (mounted)
    {
      umount(TMPFSRD_TMPFS);
    }

  if (t != NULL)
    {
      free(t->ent);
      free(t->list1);
      free(t);
    }

  return ret;
}
