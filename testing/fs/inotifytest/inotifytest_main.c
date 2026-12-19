/****************************************************************************
 * apps/testing/fs/inotifytest/inotifytest_main.c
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

/* A test of inotify:
 *
 * - read() gives an IN_CREATE event with the name of a new file;
 * - read() of a descriptor with IN_NONBLOCK and no event fails with EAGAIN;
 * - a signal with a handler (no SA_RESTART) ends a read() that waits for
 *   an event: read() fails with EINTR, as on Linux;
 * - the masks and the names of the events of a watch with IN_ALL_EVENTS
 *   (the steps "mask:..." below), in the order that Linux gives them.
 *
 * The mask steps watch a directory D, and for some steps also the file or
 * the directory itself. Each step reads all queued events (non-blocking)
 * and compares them, in order, with this list:
 *
 *   newfile    open(D/f, O_CREAT | O_WRONLY) of a new file, close:
 *              D: IN_CREATE f, IN_OPEN f, IN_CLOSE_WRITE f
 *   oldcreat   the same open of the file that exists now, close:
 *              D: IN_OPEN f, IN_CLOSE_WRITE f (no IN_CREATE)
 *   mkdir      mkdir(D/sub): D: IN_CREATE|IN_ISDIR sub
 *   filewatch  open(D/f, O_RDONLY), close:
 *              f: IN_OPEN, IN_CLOSE_NOWRITE (no name)
 *              D: IN_OPEN f, IN_CLOSE_NOWRITE f
 *   opendir    open(D/sub, O_RDONLY | O_DIRECTORY), close:
 *              sub: IN_OPEN|IN_ISDIR, IN_CLOSE_NOWRITE|IN_ISDIR
 *              D: IN_OPEN|IN_ISDIR sub, IN_CLOSE_NOWRITE|IN_ISDIR sub
 *   rmdir      rmdir(D/sub): D: IN_DELETE|IN_ISDIR sub;
 *              sub: first IN_DELETE_SELF (no IN_ISDIR)
 *   moveself   rename(D/sub2, D/sub3) of a watched directory: sub2: first
 *              IN_MOVE_SELF (no IN_ISDIR); D: IN_CREATE|IN_ISDIR sub2,
 *              IN_MOVED_FROM|IN_ISDIR sub2, IN_MOVED_TO|IN_ISDIR sub3
 *   unlink     unlink(D/f): D: IN_DELETE f
 *
 * The files are made in a new tmpfs, or in the directory that is given as
 * the argument.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/inotify.h>
#include <sys/mount.h>
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NAME               "inotifytest"
#define INOTIFYTEST_TMPFS  "/inotifytest"

/* A read() that a signal does not end in this time (ms) fails */

#define INOTIFYTEST_WAIT   2000

/* The interval between two signals to the reader (ms) */

#define INOTIFYTEST_SIGINT 200

/* The mask steps: the most events of a step, and the time (ms) that the
 * events have to arrive
 */

#define INOTIFYTEST_MAXEV  8
#define INOTIFYTEST_QUEUE  50

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct inotifytest_s
{
  FAR const char *dir;   /* The directory of the files */
  int             nfile; /* The number of files made */
  int             fails; /* The number of failed checks */
};

/* An event buffer with the alignment of struct inotify_event */

union inotifytest_buf_u
{
  struct inotify_event ev;
  char buf[sizeof(struct inotify_event) + NAME_MAX + 1];
};

/* The state of the reader thread */

struct inotifytest_reader_s
{
  int           fd;      /* The inotify descriptor */
  ssize_t       nread;   /* What read() returned */
  int           errcode; /* errno after that read() */
  volatile bool done;    /* The read() ended */
};

/* An event that a mask step wants */

struct inotifytest_exp_s
{
  uint32_t       mask;
  FAR const char *name;
};

/* The names of the mask steps, and the inotify descriptor of D */

struct inotifytest_masks_s
{
  int  dfd;
  char dir[128];
  char file[144];
  char sub[144];
  char sub2[144];
  char sub3[144];
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void result(FAR struct inotifytest_s *t, FAR const char *name,
                   bool ok, FAR const char *fmt, int a, int b)
{
  printf(NAME ": %-8s ", name);
  printf(fmt, a, b);
  printf(" %s\n", ok ? "PASS" : "FAIL");
  t->fails += !ok;
}

static void msleep(int ms)
{
  struct timespec ts;

  ts.tv_sec  = ms / 1000;
  ts.tv_nsec = (ms % 1000) * 1000000L;
  while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
    {
    }
}

/* Make a new file in the directory: one IN_CREATE event */

static void make_file(FAR struct inotifytest_s *t)
{
  char path[PATH_MAX];
  int fd;

  snprintf(path, sizeof(path), "%s/f%d", t->dir, ++t->nfile);
  fd = open(path, O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }
}

/* A new inotify descriptor that watches the directory for IN_CREATE */

static int watch_open(FAR struct inotifytest_s *t, int flags)
{
  int fd;

  fd = inotify_init1(flags | IN_CLOEXEC);
  if (fd < 0)
    {
      return -1;
    }

  if (inotify_add_watch(fd, t->dir, IN_CREATE) < 0)
    {
      close(fd);
      return -1;
    }

  return fd;
}

static void usr1_handler(int signo)
{
}

static FAR void *reader(FAR void *arg)
{
  FAR struct inotifytest_reader_s *r = arg;
  union inotifytest_buf_u u;

  r->nread   = read(r->fd, u.buf, sizeof(u.buf));
  r->errcode = errno;
  r->done    = true;
  return NULL;
}

/* read() gives the IN_CREATE event of a new file */

static void test_event(FAR struct inotifytest_s *t)
{
  union inotifytest_buf_u u;
  char name[16];
  ssize_t n;
  bool ok;
  int fd;

  fd = watch_open(t, 0);
  if (fd < 0)
    {
      result(t, "event", false, "no watch, errno %d%c", errno, ' ');
      return;
    }

  make_file(t);
  snprintf(name, sizeof(name), "f%d", t->nfile);
  n  = read(fd, u.buf, sizeof(u.buf));
  ok = n > 0 && (u.ev.mask & IN_CREATE) != 0 &&
       u.ev.len > 0 && strcmp(u.ev.name, name) == 0;
  result(t, "event", ok, "read() %d, mask 0x%x", n,
         n > 0 ? u.ev.mask : 0);
  close(fd);
}

/* With IN_NONBLOCK and no event, read() fails with EAGAIN */

static void test_nonblock(FAR struct inotifytest_s *t)
{
  union inotifytest_buf_u u;
  ssize_t n;
  int fd;

  fd = watch_open(t, IN_NONBLOCK);
  if (fd < 0)
    {
      result(t, "nonblock", false, "no watch, errno %d%c", errno, ' ');
      return;
    }

  n = read(fd, u.buf, sizeof(u.buf));
  result(t, "nonblock", n < 0 && errno == EAGAIN, "read() %d, errno %d",
         n, n < 0 ? errno : 0);
  close(fd);
}

/* A signal with a handler ends a read() that waits for an event.  The
 * signal is sent again until read() ends, so that one that comes before
 * the reader waits does not count.  If read() does not end, a new file
 * gives it an event, and the check fails.
 */

static void test_signal(FAR struct inotifytest_s *t)
{
  struct inotifytest_reader_s r;
  struct sigaction sa;
  struct sigaction old;
  pthread_t tid;
  int ms;

  r.fd = watch_open(t, 0);
  if (r.fd < 0)
    {
      result(t, "signal", false, "no watch, errno %d%c", errno, ' ');
      return;
    }

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = usr1_handler;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR1, &sa, &old);

  r.nread   = 0;
  r.errcode = 0;
  r.done    = false;
  if (pthread_create(&tid, NULL, reader, &r) != 0)
    {
      result(t, "signal", false, "pthread_create() failed%c%c", ' ', ' ');
      sigaction(SIGUSR1, &old, NULL);
      close(r.fd);
      return;
    }

  for (ms = 0; ms < INOTIFYTEST_WAIT && !r.done;
       ms += INOTIFYTEST_SIGINT)
    {
      msleep(INOTIFYTEST_SIGINT);
      if (!r.done)
        {
          pthread_kill(tid, SIGUSR1);
        }
    }

  msleep(INOTIFYTEST_SIGINT);
  if (!r.done)
    {
      make_file(t);
    }

  pthread_join(tid, NULL);
  result(t, "signal", r.nread < 0 && r.errcode == EINTR,
         "read() %d, errno %d", r.nread, r.nread < 0 ? r.errcode : 0);

  sigaction(SIGUSR1, &old, NULL);
  close(r.fd);
}

static void mask_result(FAR struct inotifytest_s *t, FAR const char *step,
                        bool ok)
{
  printf(NAME ": mask:%-8s %s\n", step, ok ? "PASS" : "FAIL");
  t->fails += !ok;
}

/* Read the queued events of fd and compare them with exp[0..nexp) */

static bool mask_check(FAR const char *step, FAR const char *watch, int fd,
                       FAR const struct inotifytest_exp_s *exp, int nexp)
{
  union
  {
    struct inotify_event ev;
    char buf[512];
  } u;

  uint32_t mask[INOTIFYTEST_MAXEV];
  char name[INOTIFYTEST_MAXEV][32];
  int n = 0;
  bool ok;
  int i;

  msleep(INOTIFYTEST_QUEUE);
  for (; ; )
    {
      FAR char *p = u.buf;
      ssize_t len = read(fd, u.buf, sizeof(u.buf));

      if (len <= 0)
        {
          break;
        }

      while (p < u.buf + len)
        {
          FAR struct inotify_event *ev = (FAR struct inotify_event *)p;

          if (n < INOTIFYTEST_MAXEV)
            {
              mask[n] = ev->mask;
              snprintf(name[n], sizeof(name[n]), "%s",
                       ev->len > 0 ? ev->name : "");
              printf("  %s %s got 0x%08" PRIx32 " %s\n", step, watch,
                     ev->mask, name[n][0] ? name[n] : "-");
              n++;
            }

          p += sizeof(struct inotify_event) + ev->len;
        }
    }

  ok = n == nexp;
  for (i = 0; ok && i < n; i++)
    {
      ok = mask[i] == exp[i].mask && strcmp(name[i], exp[i].name) == 0;
    }

  if (!ok)
    {
      for (i = 0; i < nexp; i++)
        {
          printf("  %s %s want 0x%08" PRIx32 " %s\n", step, watch,
                 exp[i].mask,
                 exp[i].name[0] ? exp[i].name : "-");
        }
    }

  return ok;
}

/* Only the first queued event of fd (Linux sends IN_IGNORED after a *_SELF
 * event, that is not compared here)
 */

static bool mask_first(FAR const char *step, FAR const char *watch, int fd,
                       uint32_t want)
{
  union inotifytest_buf_u u;
  ssize_t len;

  msleep(INOTIFYTEST_QUEUE);
  len = read(fd, u.buf, sizeof(u.buf));
  if (len < (ssize_t)sizeof(u.ev))
    {
      printf("  %s %s got nothing, want 0x%08" PRIx32 "\n", step, watch,
             want);
      return false;
    }

  printf("  %s %s got 0x%08" PRIx32 " first\n", step, watch,
         u.ev.mask);
  if (u.ev.mask != want)
    {
      printf("  %s %s want 0x%08" PRIx32 " first\n", step, watch,
             want);
    }

  return u.ev.mask == want;
}

/* A new inotify descriptor with all events of path */

static int mask_watch(FAR const char *path)
{
  int fd;

  fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (fd >= 0 && inotify_add_watch(fd, path, IN_ALL_EVENTS) < 0)
    {
      close(fd);
      return -1;
    }

  return fd;
}

static void mask_open(FAR const char *path, int flags)
{
  int fd;

  fd = open(path, flags | O_CLOEXEC, 0644);
  if (fd >= 0)
    {
      close(fd);
    }
}

static void mask_files(FAR struct inotifytest_s *t,
                       FAR struct inotifytest_masks_s *m)
{
  static const struct inotifytest_exp_s newfile[] =
  {
    {
      IN_CREATE, "f"
    },
    {
      IN_OPEN, "f"
    },
    {
      IN_CLOSE_WRITE, "f"
    }
  };

  static const struct inotifytest_exp_s oldcreat[] =
  {
    {
      IN_OPEN, "f"
    },
    {
      IN_CLOSE_WRITE, "f"
    }
  };

  static const struct inotifytest_exp_s mkdirev[] =
  {
    {
      IN_CREATE | IN_ISDIR, "sub"
    }
  };

  static const struct inotifytest_exp_s fileself[] =
  {
    {
      IN_OPEN, ""
    },
    {
      IN_CLOSE_NOWRITE, ""
    }
  };

  static const struct inotifytest_exp_s fileparent[] =
  {
    {
      IN_OPEN, "f"
    },
    {
      IN_CLOSE_NOWRITE, "f"
    }
  };

  bool ok;
  int wfd;

  mask_open(m->file, O_CREAT | O_WRONLY);
  mask_result(t, "newfile", mask_check("newfile", "D", m->dfd, newfile, 3));

  mask_open(m->file, O_CREAT | O_WRONLY);
  mask_result(t, "oldcreat",
              mask_check("oldcreat", "D", m->dfd, oldcreat, 2));

  mkdir(m->sub, 0755);
  mask_result(t, "mkdir", mask_check("mkdir", "D", m->dfd, mkdirev, 1));

  wfd = mask_watch(m->file);
  mask_open(m->file, O_RDONLY);
  ok = mask_check("filewatch", "f", wfd, fileself, 2);
  ok = mask_check("filewatch", "D", m->dfd, fileparent, 2) && ok;
  mask_result(t, "filewatch", ok);
  close(wfd);
}

static void mask_dirs(FAR struct inotifytest_s *t,
                      FAR struct inotifytest_masks_s *m)
{
  static const struct inotifytest_exp_s dirself[] =
  {
    {
      IN_OPEN | IN_ISDIR, ""
    },
    {
      IN_CLOSE_NOWRITE | IN_ISDIR, ""
    }
  };

  static const struct inotifytest_exp_s dirparent[] =
  {
    {
      IN_OPEN | IN_ISDIR, "sub"
    },
    {
      IN_CLOSE_NOWRITE | IN_ISDIR, "sub"
    }
  };

  static const struct inotifytest_exp_s rmdirev[] =
  {
    {
      IN_DELETE | IN_ISDIR, "sub"
    }
  };

  static const struct inotifytest_exp_s moveev[] =
  {
    {
      IN_CREATE | IN_ISDIR, "sub2"
    },
    {
      IN_MOVED_FROM | IN_ISDIR, "sub2"
    },
    {
      IN_MOVED_TO | IN_ISDIR, "sub3"
    }
  };

  bool ok;
  int wfd;

  wfd = mask_watch(m->sub);
  mask_open(m->sub, O_RDONLY | O_DIRECTORY);
  ok = mask_check("opendir", "sub", wfd, dirself, 2);
  ok = mask_check("opendir", "D", m->dfd, dirparent, 2) && ok;
  mask_result(t, "opendir", ok);
  close(wfd);

  wfd = mask_watch(m->sub);
  rmdir(m->sub);
  ok = mask_first("rmdir", "sub", wfd, IN_DELETE_SELF);
  ok = mask_check("rmdir", "D", m->dfd, rmdirev, 1) && ok;
  mask_result(t, "rmdir", ok);
  close(wfd);

  mkdir(m->sub2, 0755);
  wfd = mask_watch(m->sub2);
  rename(m->sub2, m->sub3);
  ok = mask_first("moveself", "sub2", wfd, IN_MOVE_SELF);
  ok = mask_check("moveself", "D", m->dfd, moveev, 3) && ok;
  mask_result(t, "moveself", ok);
  close(wfd);
  rmdir(m->sub3);
  mask_check("cleanup", "D", m->dfd, NULL, 0);
}

/* The masks of the events of a watch with IN_ALL_EVENTS */

static void test_masks(FAR struct inotifytest_s *t)
{
  static const struct inotifytest_exp_s unlinkev[] =
  {
    {
      IN_DELETE, "f"
    }
  };

  FAR struct inotifytest_masks_s *m;

  m = calloc(1, sizeof(*m));
  if (m == NULL)
    {
      mask_result(t, "setup", false);
      return;
    }

  snprintf(m->dir, sizeof(m->dir), "%s/masks", t->dir);
  snprintf(m->file, sizeof(m->file), "%s/f", m->dir);
  snprintf(m->sub, sizeof(m->sub), "%s/sub", m->dir);
  snprintf(m->sub2, sizeof(m->sub2), "%s/sub2", m->dir);
  snprintf(m->sub3, sizeof(m->sub3), "%s/sub3", m->dir);

  m->dfd = -1;
  if (mkdir(m->dir, 0755) == 0)
    {
      m->dfd = mask_watch(m->dir);
    }

  if (m->dfd < 0)
    {
      mask_result(t, "setup", false);
      rmdir(m->dir);
      free(m);
      return;
    }

  mask_files(t, m);
  mask_dirs(t, m);

  unlink(m->file);
  mask_result(t, "unlink", mask_check("unlink", "D", m->dfd, unlinkev, 1));

  close(m->dfd);
  rmdir(m->dir);
  free(m);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  struct inotifytest_s t;
  bool mounted = false;
  int i;

  t.dir   = argc > 1 ? argv[1] : INOTIFYTEST_TMPFS;
  t.nfile = 0;
  t.fails = 0;

  if (argc <= 1)
    {
#ifdef CONFIG_FS_TMPFS
      if (mount(NULL, INOTIFYTEST_TMPFS, "tmpfs", 0, NULL) < 0)
        {
          printf(NAME ": mount %s: errno %d\n", INOTIFYTEST_TMPFS, errno);
          return 1;
        }

      mounted = true;
#else
      printf("Usage: " NAME " <directory>\n");
      return 1;
#endif
    }

  test_event(&t);
  test_nonblock(&t);
  test_signal(&t);
  test_masks(&t);

  for (i = 1; i <= t.nfile; i++)
    {
      char path[PATH_MAX];

      snprintf(path, sizeof(path), "%s/f%d", t.dir, i);
      unlink(path);
    }

  if (mounted)
    {
      umount(INOTIFYTEST_TMPFS);
    }

  printf(NAME ": done, %d failed\n", t.fails);
  return t.fails != 0;
}
