/****************************************************************************
 * apps/testing/fs/pipeherd/pipeherd_main.c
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

/* A test of many blocked readers on one pipe.  Each phase starts N reader
 * threads that each read one byte.  They block, and then the writer feeds
 * the pipe.  Every byte must reach exactly one reader and no reader may
 * wait while data is in the pipe.
 *
 *   bytes   N writes of one byte.
 *   paced   the same, 2 ms apart: the readers that a write wakes run and
 *           wait again before the next write.
 *   burst   one write of N bytes.
 *   eof     the writer closes: every reader must get end-of-file.
 *   poll    as bytes, with a poll() waiter that must see POLLIN.
 *   signal  readers that wait first are interrupted by a signal while the
 *           writer feeds the pipe: the other readers must still get data.
 *   cancel  as signal, with pthread_cancel().
 *   nonblk  a read of an empty pipe with O_NONBLOCK gives EAGAIN.
 *
 * The test prints the time of the longest write() and the time for the
 * readers to get all bytes.  A write() that wakes every reader runs long
 * when N is large.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <nuttx/compiler.h>

#include <errno.h>
#include <inttypes.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define PIPEHERD_MAXN 250

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct reader_s
{
  pthread_t thread;
  int       fd;
  bool      started;
  bool      done;     /* Protected by g_lock */
  ssize_t   ret;
  int       err;
  uint8_t   byte;
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_ready;
static int g_limit = 20;
static int g_fail;
static uint8_t g_seen[256];

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint64_t now_us(void)
{
  struct timespec ts;
  uint64_t sec;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  sec = ts.tv_sec;
  return sec * 1000000 + ts.tv_nsec / 1000;
}

static uint64_t now_ms(void)
{
  return now_us() / 1000;
}

static void check(bool ok, FAR const char *what)
{
  if (!ok)
    {
      printf("pipeherd: FAIL: %s\n", what);
      g_fail++;
    }
}

static void sig_handler(int signo)
{
  UNUSED(signo);
}

static FAR void *reader_thread(FAR void *arg)
{
  FAR struct reader_s *r = arg;
  uint8_t b = 0;
  ssize_t ret;

  pthread_mutex_lock(&g_lock);
  g_ready++;
  pthread_mutex_unlock(&g_lock);

  ret = read(r->fd, &b, 1);

  r->err  = ret < 0 ? errno : 0;
  r->byte = b;
  r->ret  = ret;

  pthread_mutex_lock(&g_lock);
  r->done = true;
  pthread_mutex_unlock(&g_lock);
  return NULL;
}

static FAR void *poller_thread(FAR void *arg)
{
  FAR struct reader_s *r = arg;
  struct pollfd pfd;

  pfd.fd     = r->fd;
  pfd.events = POLLIN;

  pthread_mutex_lock(&g_lock);
  g_ready++;
  pthread_mutex_unlock(&g_lock);

  r->ret = poll(&pfd, 1, g_limit * 1000);
  r->byte = (pfd.revents & POLLIN) != 0;

  pthread_mutex_lock(&g_lock);
  r->done = true;
  pthread_mutex_unlock(&g_lock);
  return NULL;
}

static bool start(FAR struct reader_s *r, int fd,
                  FAR void *(*fn)(FAR void *))
{
  memset(r, 0, sizeof(*r));
  r->fd = fd;
  r->started = pthread_create(&r->thread, NULL, fn, r) == 0;
  return r->started;
}

/* Wait until count threads are in read(), then let them block */

static void wait_ready(int count, int settle_us)
{
  uint64_t end = now_ms() + g_limit * 1000;
  int ready;

  do
    {
      pthread_mutex_lock(&g_lock);
      ready = g_ready;
      pthread_mutex_unlock(&g_lock);
      if (ready >= count)
        {
          break;
        }

      usleep(10000);
    }
  while (now_ms() < end);

  usleep(settle_us);
}

static int count_done(FAR struct reader_s *r, int n)
{
  int i;
  int done = 0;

  pthread_mutex_lock(&g_lock);
  for (i = 0; i < n; i++)
    {
      if (r[i].started && r[i].done)
        {
          done++;
        }
    }

  pthread_mutex_unlock(&g_lock);
  return done;
}

/* Wait until want of the n readers are done or the limit is over */

static int wait_done(FAR struct reader_s *r, int n, int want)
{
  uint64_t end = now_ms() + g_limit * 1000;
  int done;

  do
    {
      done = count_done(r, n);
      if (done >= want)
        {
          break;
        }

      usleep(5000);
    }
  while (now_ms() < end);

  return done;
}

/* Close the write end (a reader that still waits gets end-of-file), join
 * the threads and close the read end.
 */

static void finish(FAR struct reader_s *r, int n, int fd, int wfd)
{
  int i;

  if (wfd >= 0)
    {
      close(wfd);
    }

  for (i = 0; i < n; i++)
    {
      if (r[i].started)
        {
          pthread_join(r[i].thread, NULL);
        }
    }

  close(fd);
}

/* Every reader of the first n got one byte and the bytes differ */

static void check_bytes(FAR struct reader_s *r, int n, FAR const char *what)
{
  int i;

  memset(g_seen, 0, sizeof(g_seen));
  for (i = 0; i < n; i++)
    {
      if (r[i].ret != 1)
        {
          printf("pipeherd: %s: reader %d got %zd (errno %d)\n",
                 what, i, r[i].ret, r[i].err);
          check(false, what);
          return;
        }

      if (g_seen[r[i].byte]++ != 0)
        {
          printf("pipeherd: %s: byte %u read twice\n", what, r[i].byte);
          check(false, what);
          return;
        }
    }
}

static void phase_bytes(FAR struct reader_s *r, int n, bool burst,
                        bool poll_waiter, int pace_us)
{
  FAR const char *name = burst ? "burst" : poll_waiter ? "poll" :
                         pace_us > 0 ? "paced" : "bytes";
  struct reader_s poller;
  uint8_t data[PIPEHERD_MAXN];
  uint64_t t0;
  uint64_t t1;
  uint64_t maxw = 0;
  int fds[2];
  int i;
  int started = 0;

  for (i = 0; i < n; i++)
    {
      data[i] = i;
    }

  check(pipe2(fds, O_CLOEXEC) == 0, "pipe");
  g_ready = 0;
  for (i = 0; i < n; i++)
    {
      started += start(&r[i], fds[0], reader_thread);
    }

  check(started == n, "pthread_create");
  if (poll_waiter)
    {
      check(start(&poller, fds[0], poller_thread), "pthread_create poll");
    }

  wait_ready(n + (poll_waiter ? 1 : 0), 200000);

  t0 = now_ms();
  if (burst)
    {
      check(write(fds[1], data, n) == n, "write");
    }
  else
    {
      for (i = 0; i < n; i++)
        {
          uint64_t w0 = now_us();

          check(write(fds[1], &data[i], 1) == 1, "write");
          w0 = now_us() - w0;
          if (w0 > maxw)
            {
              maxw = w0;
            }

          if (pace_us > 0)
            {
              usleep(pace_us);
            }
        }
    }

  i = wait_done(r, n, n);
  t1 = now_ms();
  check(i == n, "a reader waits while data was written");
  if (i == n)
    {
      check_bytes(r, n, name);
    }

  if (poll_waiter)
    {
      pthread_join(poller.thread, NULL);
      check(poller.ret == 1 && poller.byte == 1, "poll() sees POLLIN");
    }

  printf("pipeherd: %-6s n=%d readers done=%d in %" PRIu64 " ms, longest "
         "write %" PRIu64 " us\n", name, n, i, t1 - t0, maxw);
  finish(r, n, fds[0], fds[1]);
}

static void phase_eof(FAR struct reader_s *r, int n)
{
  int fds[2];
  int i;
  int started = 0;

  check(pipe2(fds, O_CLOEXEC) == 0, "pipe");
  g_ready = 0;
  for (i = 0; i < n; i++)
    {
      started += start(&r[i], fds[0], reader_thread);
    }

  check(started == n, "pthread_create");
  wait_ready(n, 200000);
  close(fds[1]);
  i = wait_done(r, n, n);
  check(i == n, "close of the write end wakes every reader");
  for (i = 0; i < n; i++)
    {
      if (r[i].done)
        {
          check(r[i].ret == 0, "end-of-file gives 0");
        }
    }

  printf("pipeherd: eof    n=%d readers done=%d\n", n, count_done(r, n));
  finish(r, n, fds[0], -1);
}

/* The first nv readers (the first to wait, so the first to wake) are the
 * victims: a signal or a cancel hits each one right after a write.  The
 * other readers must all get a byte.
 */

static void phase_victim(FAR struct reader_s *r, int n, bool cancel)
{
  FAR const char *name = cancel ? "cancel" : "signal";
  struct sigaction sa;
  uint8_t data[PIPEHERD_MAXN];
  uint8_t left[PIPEHERD_MAXN];
  int nv = n / 4 + 1;
  int fds[2];
  int i;
  int ok;
  ssize_t nleft;

  for (i = 0; i < n; i++)
    {
      data[i] = i;
    }

  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = sig_handler;
  sigaction(SIGUSR1, &sa, NULL);

  check(pipe2(fds, O_CLOEXEC) == 0, "pipe");
  g_ready = 0;
  for (i = 0; i < n; i++)
    {
      check(start(&r[i], fds[0], reader_thread), "pthread_create");
      wait_ready(i + 1, 20000);
    }

  usleep(200000);

  for (i = 0; i < n; i++)
    {
      check(write(fds[1], &data[i], 1) == 1, "write");
      if (i < nv)
        {
          if (cancel)
            {
              pthread_cancel(r[i].thread);
            }
          else
            {
              pthread_kill(r[i].thread, SIGUSR1);
            }
        }
    }

  /* The survivors must all be done.  A victim is done or gone. */

  ok = 0;
  for (i = nv; i < n; i++)
    {
      uint64_t end = now_ms() + g_limit * 1000;
      bool done;

      do
        {
          pthread_mutex_lock(&g_lock);
          done = r[i].done;
          pthread_mutex_unlock(&g_lock);
          if (done)
            {
              break;
            }

          usleep(5000);
        }
      while (now_ms() < end);

      ok += done;
    }

  nleft = fcntl(fds[0], F_GETFL);
  fcntl(fds[0], F_SETFL, nleft | O_NONBLOCK);
  nleft = read(fds[0], left, sizeof(left));
  if (nleft < 0)
    {
      nleft = 0;
    }

  printf("pipeherd: %-6s n=%d victims=%d survivors done=%d of %d, "
         "bytes left in pipe=%zd\n", name, n, nv, ok, n - nv, nleft);
  check(ok == n - nv, "a survivor waits while data was written");

  /* A reader of the survivors that is not done waits in read() with a
   * closed end it never sees: the close below wakes it.
   */

  finish(&r[nv], n - nv, fds[0], fds[1]);
  for (i = 0; i < nv; i++)
    {
      if (r[i].started)
        {
          pthread_join(r[i].thread, NULL);
        }
    }

  memset(g_seen, 0, sizeof(g_seen));
  for (i = 0; i < n; i++)
    {
      if (r[i].done && r[i].ret == 1)
        {
          check(g_seen[r[i].byte]++ == 0, "byte read twice");
        }
    }

  for (i = 0; i < nleft; i++)
    {
      check(g_seen[left[i]]++ == 0, "byte read twice (left in pipe)");
    }
}

static void phase_nonblock(void)
{
  uint8_t b;
  int fds[2];

  check(pipe2(fds, O_CLOEXEC) == 0, "pipe");
  fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
  check(read(fds[0], &b, 1) < 0 && errno == EAGAIN,
        "O_NONBLOCK read of an empty pipe gives EAGAIN");
  check(write(fds[1], "x", 1) == 1, "write");
  check(read(fds[0], &b, 1) == 1 && b == 'x', "O_NONBLOCK read gets data");
  check(read(fds[0], &b, 1) < 0 && errno == EAGAIN, "EAGAIN again");
  printf("pipeherd: nonblk done\n");
  close(fds[0]);
  close(fds[1]);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR struct reader_s *r;
  int n = 32;

  if (argc > 1)
    {
      n = atoi(argv[1]);
    }

  if (argc > 2)
    {
      g_limit = atoi(argv[2]);
    }

  if (n < 4 || n > PIPEHERD_MAXN)
    {
      printf("usage: pipeherd [N (4..%d) [LIMIT_S]]\n", PIPEHERD_MAXN);
      return EXIT_FAILURE;
    }

  r = calloc(n, sizeof(*r));
  if (r == NULL)
    {
      return EXIT_FAILURE;
    }

  phase_nonblock();
  phase_bytes(r, n, false, false, 0);
  phase_bytes(r, n, false, false, 2000);
  phase_bytes(r, n, true, false, 0);
  phase_bytes(r, n, false, true, 0);
  phase_eof(r, n);
  phase_victim(r, n, false);
  phase_victim(r, n, true);

  free(r);
  printf("pipeherd: %s (%d failures)\n", g_fail == 0 ? "PASS" : "FAIL",
         g_fail);
  return g_fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
