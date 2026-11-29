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
 *   an event: read() fails with EINTR, as on Linux.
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

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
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
