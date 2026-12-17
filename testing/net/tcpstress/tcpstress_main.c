/****************************************************************************
 * apps/testing/net/tcpstress/tcpstress_main.c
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

/* A stress test of the list of active TCP connections.
 *
 *   tcpstress [SECONDS [CLIENTS [OUTSIDE]]]
 *
 * Default: 30 seconds, 4 client threads, OUTSIDE 10.0.2.2.
 *
 * A server thread accepts on 127.0.0.1.  Each client thread connects,
 * sends one byte, waits for the one-byte reply of the server and closes.
 * A client has at most one connection that the server did not accept yet,
 * so the listen backlog does not fill, and every loopback connect must
 * complete.  The client closes first, so its connections stay in TIME_WAIT
 * and the connection pool must reclaim them.
 *
 * One more thread connects to port 9 of OUTSIDE over another device all
 * the time.  The user network of QEMU refuses each connect with a reset,
 * so the failed-connect path runs on that device while the clients add
 * and remove connections on lo.  "none" leaves this thread out.
 *
 * Each error prints a line with the call, errno, the local port and the
 * /proc/net/tcp line of the connection, if there is one.  An open
 * connection that is not in /proc/net/tcp is not in the list of active
 * connections.  The refused outside connects and the accept() time-outs
 * of the idle server are expected.  At the end one more loopback connect
 * and accept must work.
 *
 * Exit status: 0 PASS, 1 FAIL, 2 HANG (a thread made no progress for
 * TCPSTRESS_HANG_MS).
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <arpa/inet.h>
#include <errno.h>
#include <inttypes.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TCPSTRESS_MAXCLIENTS  16
#define TCPSTRESS_NTHREADS    (TCPSTRESS_MAXCLIENTS + 2)
#define TCPSTRESS_MAXERRLINES 50
#define TCPSTRESS_HANG_MS     20000
#define TCPSTRESS_BACKLOG     16
#define TCPSTRESS_TIMEOUT     10    /* Socket time limit of the clients, s */
#define TCPSTRESS_OUTTIMEOUT  2     /* Socket time limit of outside, s */
#define TCPSTRESS_OUTPORT     9     /* The discard port */
#define TCPSTRESS_OUTPAUSE    20000 /* Pause between outside connects, us */

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum tcpstress_role_e
{
  TCPSTRESS_SERVER = 0,
  TCPSTRESS_CLIENT,
  TCPSTRESS_OUTSIDE
};

struct tcpstress_s;

struct tcpstress_thread_s
{
  FAR struct tcpstress_s *ts;      /* The test */
  pthread_t                thread;
  int                      id;     /* 0 is the server */
  enum tcpstress_role_e    role;
  volatile uint32_t        last;   /* Time of the last progress, ms */
  volatile bool            done;
};

struct tcpstress_s
{
  struct tcpstress_thread_s threads[TCPSTRESS_NTHREADS];
  struct sockaddr_in        addr;          /* The address of the listener */
  struct sockaddr_in        outaddr;       /* The outside address */
  pthread_mutex_t           lock;          /* For the counters */
  volatile bool             stop;
  volatile int              clients_left;  /* The server serves them */
  int                       listen;
  uint32_t                  start;
  long                      conns;
  long                      accepts;
  long                      errors;
  long                      out_refused;
  long                      out_connected;
  long                      acc_again;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint32_t now_ms(void)
{
  struct timespec tp;

  clock_gettime(CLOCK_MONOTONIC, &tp);
  return tp.tv_sec * 1000 + tp.tv_nsec / 1000000;
}

static FAR const char *role_name(enum tcpstress_role_e role)
{
  return role == TCPSTRESS_SERVER ? "server" :
         role == TCPSTRESS_CLIENT ? "client" : "outside";
}

static void set_timeouts(int sd, int secs)
{
  struct timeval tv;

  tv.tv_sec  = secs;
  tv.tv_usec = 0;
  setsockopt(sd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  setsockopt(sd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

static void count(FAR struct tcpstress_s *ts, FAR long *counter)
{
  pthread_mutex_lock(&ts->lock);
  (*counter)++;
  pthread_mutex_unlock(&ts->lock);
}

/* Find the /proc/net/tcp line with the local address 127.0.0.1:port */

static void proc_line(int port, FAR char *buf, size_t len)
{
  FAR FILE *f = fopen("/proc/net/tcp", "re");
  char line[160];
  int n = 0;

  if (f == NULL)
    {
      snprintf(buf, len, "; no /proc/net/tcp (errno %d)", errno);
      return;
    }

  while (fgets(line, sizeof(line), f) != NULL)
    {
      FAR char *p = strstr(line, " 127.0.0.1:");

      n++;
      if (p != NULL && atoi(p + 11) == port)
        {
          line[strcspn(line, "\n")] = '\0';
          snprintf(buf, len, "; /proc/net/tcp: \"%s\"", line);
          fclose(f);
          return;
        }
    }

  fclose(f);
  snprintf(buf, len, "; NOT in /proc/net/tcp (%d lines)", n);
}

/* Count and print an unexpected error of a thread */

static void report(FAR struct tcpstress_thread_s *t, FAR const char *call,
                   int err, uint32_t t0, int sd)
{
  FAR struct tcpstress_s *ts = t->ts;
  struct sockaddr_in la;
  struct sockaddr_in pa;
  socklen_t ll = sizeof(la);
  socklen_t pl = sizeof(pa);
  int lport = 0;
  int pport = 0;
  int cport;
  char where[200];

  if (sd >= 0)
    {
      if (getsockname(sd, (FAR struct sockaddr *)&la, &ll) == 0)
        {
          lport = ntohs(la.sin_port);
        }

      if (getpeername(sd, (FAR struct sockaddr *)&pa, &pl) == 0)
        {
          pport = ntohs(pa.sin_port);
        }
    }

  /* The client end of the connection: its own port, or the peer port of
   * the server.
   */

  cport = t->role == TCPSTRESS_SERVER ? pport : lport;
  where[0] = '\0';
  if (cport != 0)
    {
      proc_line(cport, where, sizeof(where));
    }

  pthread_mutex_lock(&ts->lock);
  if (ts->errors++ < TCPSTRESS_MAXERRLINES)
    {
      printf("tcpstress: ERROR at %" PRIu32 " ms: thread %d (%s) %s: "
             "errno %d after %" PRIu32 " ms; local port %d, "
             "peer port %d%s\n",
             now_ms() - ts->start, t->id, role_name(t->role), call, err,
             now_ms() - t0, lport, pport, where);
    }

  pthread_mutex_unlock(&ts->lock);
}

static void server(FAR struct tcpstress_thread_s *t)
{
  FAR struct tcpstress_s *ts = t->ts;
  char buf[8];
  ssize_t n;
  uint32_t t0;
  int sd;

  while (!ts->stop || ts->clients_left > 0)
    {
      t0 = now_ms();
      sd = accept4(ts->listen, NULL, NULL, SOCK_CLOEXEC);
      t->last = now_ms();
      if (sd < 0)
        {
          if (errno == EAGAIN)
            {
              count(ts, &ts->acc_again);
            }
          else
            {
              report(t, "accept", errno, t0, -1);
              usleep(1000);
            }

          continue;
        }

      count(ts, &ts->accepts);
      set_timeouts(sd, TCPSTRESS_TIMEOUT);
      t0 = now_ms();
      if (send(sd, "y", 1, 0) != 1)
        {
          report(t, "send", errno, t0, sd);
        }

      t0 = now_ms();
      while ((n = recv(sd, buf, sizeof(buf), 0)) > 0)
        {
        }

      if (n < 0)
        {
          report(t, "recv", errno, t0, sd);
        }

      close(sd);
    }
}

static void client(FAR struct tcpstress_thread_s *t)
{
  FAR struct tcpstress_s *ts = t->ts;
  uint32_t t0;
  ssize_t n;
  char c;
  int sd;

  while (!ts->stop)
    {
      t0 = now_ms();
      sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
      t->last = now_ms();
      if (sd < 0)
        {
          report(t, "socket", errno, t0, -1);
          usleep(2000);
          continue;
        }

      set_timeouts(sd, TCPSTRESS_TIMEOUT);
      t0 = now_ms();
      if (connect(sd, (FAR struct sockaddr *)&ts->addr,
                  sizeof(ts->addr)) < 0)
        {
          report(t, "connect", errno, t0, sd);
        }
      else
        {
          t0 = now_ms();
          if (send(sd, "x", 1, 0) != 1)
            {
              report(t, "send", errno, t0, sd);
            }
          else
            {
              t0 = now_ms();
              n = recv(sd, &c, 1, 0);
              if (n < 0)
                {
                  report(t, "recv", errno, t0, sd);
                }
              else if (n == 0)
                {
                  report(t, "recv (end of file)", 0, t0, sd);
                }
            }

          count(ts, &ts->conns);
        }

      close(sd);
    }

  pthread_mutex_lock(&ts->lock);
  ts->clients_left--;
  pthread_mutex_unlock(&ts->lock);
}

static void outside(FAR struct tcpstress_thread_s *t)
{
  FAR struct tcpstress_s *ts = t->ts;
  uint32_t t0;
  int sd;

  while (!ts->stop)
    {
      t0 = now_ms();
      sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
      t->last = now_ms();
      if (sd < 0)
        {
          report(t, "socket", errno, t0, -1);
        }
      else
        {
          set_timeouts(sd, TCPSTRESS_OUTTIMEOUT);
          t0 = now_ms();
          if (connect(sd, (FAR struct sockaddr *)&ts->outaddr,
                      sizeof(ts->outaddr)) == 0)
            {
              count(ts, &ts->out_connected);
            }
          else if (errno == ECONNREFUSED)
            {
              count(ts, &ts->out_refused);
            }
          else
            {
              report(t, "connect (outside)", errno, t0, -1);
            }

          close(sd);
        }

      usleep(TCPSTRESS_OUTPAUSE);
    }
}

static FAR void *thread_main(FAR void *arg)
{
  FAR struct tcpstress_thread_s *t = arg;

  switch (t->role)
    {
      case TCPSTRESS_SERVER:
        server(t);
        break;

      case TCPSTRESS_CLIENT:
        client(t);
        break;

      default:
        outside(t);
        break;
    }

  t->done = true;
  return NULL;
}

/* One more loopback connect and accept on a new listener */

static int probe(void)
{
  struct sockaddr_in addr;
  socklen_t len = sizeof(addr);
  int one = 1;
  int err = 0;
  int ld;
  int sd = -1;
  int cd = -1;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  ld = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (ld < 0)
    {
      err = errno;
      goto out;
    }

  setsockopt(ld, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  if (bind(ld, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0 ||
      listen(ld, 4) < 0 ||
      getsockname(ld, (FAR struct sockaddr *)&addr, &len) < 0)
    {
      err = errno;
      goto out;
    }

  set_timeouts(ld, TCPSTRESS_TIMEOUT);
  sd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (sd < 0)
    {
      err = errno;
      goto out;
    }

  set_timeouts(sd, TCPSTRESS_TIMEOUT);
  if (connect(sd, (FAR struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
      err = errno;
      goto out;
    }

  cd = accept4(ld, NULL, NULL, SOCK_CLOEXEC);
  if (cd < 0)
    {
      err = errno;
    }

out:
  printf("tcpstress: probe: loopback connect and accept %s (errno %d)\n",
         err != 0 ? "FAILED" : "ok", err);

  if (cd >= 0)
    {
      close(cd);
    }

  if (sd >= 0)
    {
      close(sd);
    }

  if (ld >= 0)
    {
      close(ld);
    }

  return err != 0 ? -1 : 0;
}

/* Run the threads.  Return 0 when they end, or 2 if one of them makes no
 * progress for TCPSTRESS_HANG_MS.
 */

static int run(FAR struct tcpstress_s *ts, int nthreads, uint32_t secs)
{
  pthread_attr_t attr;
  uint32_t last;
  uint32_t idle;
  bool alldone;
  int ret;
  int i;

  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, CONFIG_TESTING_TCPSTRESS_STACKSIZE);

  ts->start = now_ms();
  for (i = 0; i < nthreads; i++)
    {
      ts->threads[i].last = ts->start;
      ret = pthread_create(&ts->threads[i].thread, &attr, thread_main,
                           &ts->threads[i]);
      if (ret != 0)
        {
          printf("tcpstress: pthread_create: %d\n", ret);
          ts->stop = true;
          nthreads = i;
          break;
        }
    }

  pthread_attr_destroy(&attr);

  /* Stop at the end of the time, or at the first thread without progress.
   * Read the time of the last progress before the time now: a thread can
   * change it at any moment.
   */

  do
    {
      sleep(1);
      if (now_ms() - ts->start >= secs * 1000)
        {
          ts->stop = true;
        }

      alldone = true;
      for (i = 0; i < nthreads; i++)
        {
          if (ts->threads[i].done)
            {
              continue;
            }

          alldone = false;
          last    = ts->threads[i].last;
          idle    = now_ms() - last;
          if (idle > TCPSTRESS_HANG_MS)
            {
              printf("tcpstress: HANG: thread %d (%s) made no progress "
                     "for %" PRIu32 " ms; %ld connections, %ld accepts, "
                     "%ld errors\n",
                     i, role_name(ts->threads[i].role), idle, ts->conns,
                     ts->accepts, ts->errors);
              return 2;
            }
        }
    }
  while (!alldone);

  for (i = 0; i < nthreads; i++)
    {
      pthread_join(ts->threads[i].thread, NULL);
    }

  return ret != 0 ? 1 : 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR struct tcpstress_s *ts;
  FAR const char *outaddr = "10.0.2.2";
  socklen_t len;
  uint32_t secs = 30;
  int nclients = 4;
  int nthreads;
  int one = 1;
  int ret;
  int i;

  if (argc > 1)
    {
      secs = strtoul(argv[1], NULL, 0);
    }

  if (argc > 2)
    {
      nclients = atoi(argv[2]);
      if (nclients < 1 || nclients > TCPSTRESS_MAXCLIENTS)
        {
          nclients = 4;
        }
    }

  if (argc > 3)
    {
      outaddr = argv[3];
    }

  ts = calloc(1, sizeof(*ts));
  if (ts == NULL)
    {
      printf("tcpstress: FAIL: no memory\n");
      return EXIT_FAILURE;
    }

  pthread_mutex_init(&ts->lock, NULL);
  nthreads = nclients + 1;
  for (i = 0; i < TCPSTRESS_NTHREADS; i++)
    {
      ts->threads[i].ts   = ts;
      ts->threads[i].id   = i;
      ts->threads[i].role = i == 0 ? TCPSTRESS_SERVER :
                            i <= nclients ? TCPSTRESS_CLIENT :
                            TCPSTRESS_OUTSIDE;
    }

  if (strcmp(outaddr, "none") != 0)
    {
      ts->outaddr.sin_family      = AF_INET;
      ts->outaddr.sin_port        = htons(TCPSTRESS_OUTPORT);
      ts->outaddr.sin_addr.s_addr = inet_addr(outaddr);
      nthreads++;
    }

  signal(SIGPIPE, SIG_IGN);
  printf("tcpstress: %" PRIu32 " s, %d clients, outside %s\n",
         secs, nclients, outaddr);

  ts->addr.sin_family      = AF_INET;
  ts->addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  len = sizeof(ts->addr);

  ts->listen = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (ts->listen < 0)
    {
      printf("tcpstress: FAIL: socket: errno %d\n", errno);
      ret = EXIT_FAILURE;
      goto errout;
    }

  setsockopt(ts->listen, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  if (bind(ts->listen, (FAR struct sockaddr *)&ts->addr,
           sizeof(ts->addr)) < 0 ||
      listen(ts->listen, TCPSTRESS_BACKLOG) < 0 ||
      getsockname(ts->listen, (FAR struct sockaddr *)&ts->addr, &len) < 0)
    {
      printf("tcpstress: FAIL: listen: errno %d\n", errno);
      close(ts->listen);
      ret = EXIT_FAILURE;
      goto errout;
    }

  /* The server looks at the stop flag at least once a second */

  set_timeouts(ts->listen, 1);
  ts->clients_left = nclients;

  ret = run(ts, nthreads, secs);
  if (ret == 2)
    {
      /* The threads are still in their calls: leave them and their
       * memory.  The exit of the task ends them.
       */

      fflush(stdout);
      _exit(2);
    }

  close(ts->listen);
  if (probe() < 0)
    {
      ret = 1;
    }

  printf("tcpstress: %ld connections, %ld accepts, %ld errors, "
         "outside refused %ld, connected %ld, accept EAGAIN %ld\n",
         ts->conns, ts->accepts, ts->errors, ts->out_refused,
         ts->out_connected, ts->acc_again);

  if (nthreads > nclients + 1 && ts->out_refused == 0)
    {
      printf("tcpstress: note: no outside connect was refused, so the "
             "failed-connect path did not run\n");
    }

  if (ret != 0 || ts->conns == 0 || ts->errors > 0)
    {
      printf("tcpstress: FAIL\n");
      ret = EXIT_FAILURE;
    }
  else
    {
      printf("tcpstress: PASS\n");
      ret = EXIT_SUCCESS;
    }

errout:
  pthread_mutex_destroy(&ts->lock);
  free(ts);
  return ret;
}
