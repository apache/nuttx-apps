/****************************************************************************
 * apps/testing/net/webclient/host/fake.c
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
#include <nuttx/compiler.h>

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef CONFIG_WEBCLIENT_NET_LOCAL
#  include <sys/un.h>
#endif

#include "fake.h"
#include "webclient_internal.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define FAKE_ADDR htonl(0xc0000207)   /* 192.0.2.7, only for examples */

/* A timeout from this number of seconds on is as none: poll() has an int
 * for the milliseconds.
 */

#define FAKE_LONG (INT_MAX / 1000)

/****************************************************************************
 * Private Types
 ****************************************************************************/

union block_u
{
  size_t size;
  max_align_t align;
};

struct webclient_tls_connection
{
  FAR struct webclient_conn_s *lower; /* The one to the proxy, or NULL */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct webclient_tls_connection g_conn; /* The only one */
static struct webclient_tls_connection g_gone; /* After an error */
static uint32_t g_random;
static bool g_waited;            /* The last answer was EAGAIN */
static unsigned int g_want;      /* What the last call would wait for */
static int g_ninfo;              /* Results of getaddrinfo() */
static bool g_connecting;        /* connect() has begun */
static bool g_nonblock;          /* The connection does not block */
static bool g_ended;             /* The library knows the end */
static uint64_t g_since;         /* When the present operation began */
static bool g_waiting;           /* A signal came, but it goes on */
static char g_port[8];           /* The last port of connect() */
static size_t g_offset;          /* In the answer */
static FAR const char *g_name;   /* The last name that was looked up */
static int g_domain;             /* Of the socket */

/****************************************************************************
 * Private Function Prototypes
 ****************************************************************************/

int fake_snprintf(FAR char *buf, size_t size, FAR const char *format, ...);

/****************************************************************************
 * Public Data
 ****************************************************************************/

struct fake_s g_fake;
struct timeval g_fake_timeouts[2];

const struct fake_case_s g_fake_cases[] =
{
  {
    "http", "http://a.test/dir/file?x=1", NULL,
    {
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    }
  },
  {
    "https, chunks", "https://a.test/dir/file?x=1", NULL,
    {
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
      "4\r\nbody\r\n0\r\n\r\n"
    }
  },
  {
    "http, proxy", "http://a.test/", "http://proxy.test:3128",
    {
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    }
  },
  {
    "https, proxy", "https://a.test/", "http://proxy.test:3128",
    {
      "HTTP/1.1 200 OK\r\n\r\n"
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    }
  },
  {
    "http, redirection", "http://a.test/dir/file", NULL,
    {
      "HTTP/1.1 302 Found\r\nLocation: ../b?c\r\n\r\n",
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    }
  },
  {
    "https, proxy, redirection", "http://a.test/dir/file",
    "http://proxy.test:3128",
    {
      "HTTP/1.1 302 Found\r\nLocation: https://b.test:8443/b\r\n\r\n",
      "HTTP/1.1 200 OK\r\n\r\n"
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    }
  },
#ifdef CONFIG_WEBCLIENT_NET_LOCAL
  {
    "http, local socket", "http://a.test/dir/file", NULL,
    {
      "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nbody"
    },
    FAKE_PATH
  },
#endif
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fails
 *
 * Description:
 *   Count a call, and is this the one that has to fail?
 *
 ****************************************************************************/

static bool fails(FAR const char *name)
{
  if (g_fake.ncalls < FAKE_MAXCALLS)
    {
      g_fake.calls[g_fake.ncalls] = name;
    }

  if (++g_fake.ncalls != g_fake.fail_call)
    {
      return false;
    }

  g_want = strstr(name, "recv") != NULL ? CONN_WANT_READ : CONN_WANT_WRITE;
  errno  = g_fake.fail_errno;
  return true;
}

/****************************************************************************
 * Name: next_random
 ****************************************************************************/

static uint32_t next_random(void)
{
  g_random = g_random * 1103515245 + 12345;
  return g_random >> 16;
}

/****************************************************************************
 * Name: piece
 *
 * Description:
 *   How many bytes does a call take?
 *
 ****************************************************************************/

static size_t piece(size_t len)
{
  size_t max;

  if (g_fake.seed == 0)
    {
      return len;
    }

  max = g_fake.seed == 1 ? 1 : next_random() % 23 + 1;
  return len < max ? len : max;
}

/****************************************************************************
 * Name: must_wait
 *
 * Description:
 *   A socket without blocking often has nothing to do.
 *
 ****************************************************************************/

static bool must_wait(unsigned int want)
{
  g_want = want;
  if (!g_nonblock || g_fake.seed == 0)
    {
      return false;
    }

  g_waited = !g_waited && (g_fake.seed == 1 || next_random() % 2 == 0);
  return g_waited;
}

/****************************************************************************
 * Name: begin
 *
 * Description:
 *   A new connection, which gives the next answer.
 *
 ****************************************************************************/

static int begin(bool tls)
{
  int n = g_fake.nconnect;

  FAKE_CHECK(g_fake.nopen == 1);
  if (n >= g_fake.nanswers)
    {
      return -ECONNREFUSED;
    }

  g_fake.nconnect++;
  g_fake.tls[n] = tls;
  g_offset      = 0;
  g_ended       = false;
  return 0;
}

/****************************************************************************
 * Name: block
 *
 * Description:
 *   A socket waits until the operation is possible, until a signal comes, or
 *   until the end of a timeout in ms.  UINT64_MAX is none.  If two of them
 *   come at the same time, the first one in this order counts.
 *
 * Returned Value:
 *   1 if the operation is possible, else 0 with errno
 *
 ****************************************************************************/

static int block(enum fake_op_e op, uint64_t timeout)
{
  uint64_t ready = g_fake.delay[op] == FAKE_NEVER ? UINT64_MAX :
                   g_since + g_fake.delay[op];
  uint64_t last = timeout == UINT64_MAX ? timeout : g_fake.clock + timeout;
  uint64_t signal = g_fake.signals == 0 ? UINT64_MAX :
                    (g_fake.clock / g_fake.signals + 1) * g_fake.signals;

  if (ready <= last && ready <= signal)
    {
      g_fake.clock = ready > g_fake.clock ? ready : g_fake.clock;
      return 1;
    }

  FAKE_CHECK(last != UINT64_MAX || signal != UINT64_MAX);
  g_fake.clock = last < signal ? last : signal;
  errno        = last < signal ? EAGAIN : EINTR;
  return 0;
}

/****************************************************************************
 * Name: timeout_of
 *
 * Description:
 *   The timeout of a socket in ms.  One microsecond is not 0.
 *
 ****************************************************************************/

static uint64_t timeout_of(FAR const struct timeval *tv)
{
  uint64_t us = (uint64_t)tv->tv_sec * 1000000 + tv->tv_usec;

  return us == 0 || tv->tv_sec >= FAKE_LONG ? UINT64_MAX :
                                              (us + 999) / 1000;
}

/****************************************************************************
 * Name: wait_for
 *
 * Description:
 *   send() and recv() wait here.  If a signal ends this, the time goes on in
 *   poll() or in the next call.
 *
 * Returned Value:
 *   True if the operation is possible, else false with errno
 *
 ****************************************************************************/

static bool wait_for(enum fake_op_e op)
{
  if (must_wait(op == FAKE_RECV ? CONN_WANT_READ : CONN_WANT_WRITE))
    {
      errno = EAGAIN;
      return false;
    }

  /* The time of the operation begins again only after the last one ended */

  if (!g_waiting)
    {
      g_since = g_fake.clock;
    }

  if (block(op, timeout_of(&g_fake_timeouts[op == FAKE_SEND])) == 0)
    {
      g_waiting = errno == EINTR;
      return false;
    }

  g_waiting = false;
  return true;
}

#ifdef CONFIG_WEBCLIENT_NET_LOCAL
/****************************************************************************
 * Name: check_local
 *
 * Description:
 *   Is this the address of FAKE_PATH?
 *
 ****************************************************************************/

static void check_local(FAR const struct sockaddr *addr, socklen_t len)
{
  FAR const struct sockaddr_un *un = (FAR const struct sockaddr_un *)addr;
  size_t i;

  FAKE_CHECK(len == sizeof(*un) && un->sun_family == AF_LOCAL);
  FAKE_CHECK(strcmp(un->sun_path, FAKE_PATH) == 0);
  for (i = sizeof(FAKE_PATH); i < sizeof(un->sun_path); i++)
    {
      FAKE_CHECK(un->sun_path[i] == '\0');
    }

#ifdef __APPLE__
  FAKE_CHECK(un->sun_len == SUN_LEN(un));
#endif
  g_name = FAKE_PATH;
}
#endif

/****************************************************************************
 * Name: note_host
 *
 * Description:
 *   Keep where the connection goes to.
 *
 ****************************************************************************/

static void note_host(FAR const char *hostname, FAR const char *port)
{
  FAR char *host = g_fake.host[g_fake.nconnect - 1];

  strlcpy(host, hostname, sizeof(g_fake.host[0]));
  if (*port != '\0')
    {
      strlcat(host, ":", sizeof(g_fake.host[0]));
      strlcat(host, port, sizeof(g_fake.host[0]));
    }
}

/****************************************************************************
 * Name: get and put
 *
 * Description:
 *   The data of the connection that is open now
 *
 ****************************************************************************/

static ssize_t get(FAR void *buf, size_t len)
{
  FAR const struct fake_answer_s *a;

  FAKE_CHECK(g_fake.nopen == 1 && g_fake.nconnect > 0 && len > 0);
  FAKE_CHECK(!g_ended);
  a       = &g_fake.answers[g_fake.nconnect - 1];
  len     = piece(len < a->len - g_offset ? len : a->len - g_offset);
  g_ended = len == 0;
  if (len > 0)
    {
      memcpy(buf, a->data + g_offset, len);
    }

  g_offset += len;
  return len;
}

static ssize_t put(FAR const void *buf, size_t len)
{
  int n = g_fake.nconnect - 1;

  FAKE_CHECK(g_fake.nopen == 1 && n >= 0 && len > 0 && !g_ended);
  len = piece(len);
  FAKE_CHECK(g_fake.nsent[n] + len < FAKE_MAXSENT);
  memcpy(g_fake.sent[n] + g_fake.nsent[n], buf, len);
  g_fake.nsent[n] += len;
  return len;
}

/****************************************************************************
 * Name: skip_connect
 *
 * Description:
 *   Without a proxy, but with answers that are made for one: skip the answer
 *   to CONNECT.  This is what the library has to do with a proxy.
 *
 * Returned Value:
 *   Zero, or what webclient_perform() has to return
 *
 ****************************************************************************/

static noinline_function int skip_connect(void)
{
  FAR const struct fake_answer_s *a = &g_fake.answers[g_fake.nconnect - 1];
  struct webclient_parser_s p;
  struct webclient_event_s ev;
  size_t used;
  int ret;

  webclient_parser_init(&p, WEBCLIENT_PARSER_CONNECT);
  do
    {
      ret = webclient_parser_next(&p, a->data + g_offset, a->len - g_offset,
                                  &used, &ev);
      g_offset += used;
      if (ev.type == WEBCLIENT_EVENT_STATUS && ev.status / 100 != 2)
        {
          return ev.status == 407 ? -EPERM : -EIO;
        }

      if (ret == 0 && ev.type == WEBCLIENT_EVENT_NONE)
        {
          ret = webclient_parser_eof(&p);
          FAKE_CHECK(ret < 0);
        }
    }
  while (ret == 0 && ev.type != WEBCLIENT_EVENT_HEADERS_END);

  return ret;
}

/****************************************************************************
 * Name: add_block
 *
 * Description:
 *   Count an allocation.
 *
 ****************************************************************************/

static FAR void *add_block(FAR const char *name, size_t size)
{
  FAR union block_u *block;

  if (fails(name))
    {
      return NULL;
    }

  block = malloc(sizeof(union block_u) + size);
  FAKE_CHECK(block != NULL);

  /* What malloc() gives has no known value */

  memset(block + 1, 0xa5, size);
  block->size  = size;
  g_fake.heap += size;
  g_fake.nblocks++;
  if (g_fake.heap > g_fake.peak)
    {
      g_fake.peak = g_fake.heap;
    }

  return block + 1;
}

/****************************************************************************
 * Name: tls_connect and the other functions of TLS
 *
 * Description:
 *   The text is not encrypted.  In a tunnel all of it goes through the
 *   connection to the proxy.
 *
 ****************************************************************************/

static int tls_failed(FAR struct webclient_tls_connection **connp, int ret)
{
  /* The connection is not there any more, and nobody may use it */

  if (g_fake.nopen > 0)
    {
      g_fake.nopen--;
      *connp = &g_gone;
    }

  return ret;
}

static int tls_connect(FAR void *ctx, FAR const char *hostname,
                       FAR const char *port, unsigned int timeout,
                       FAR struct webclient_tls_connection **connp)
{
  int ret;

  FAKE_CHECK((*connp == NULL && g_fake.nopen == 0) ||
             (*connp == &g_conn && g_nonblock && g_fake.nopen == 1));
  FAKE_CHECK(timeout == g_fake.timeout);
  g_nonblock = g_fake.nonblock;
  if (fails("tls_connect"))
    {
      return g_nonblock && (errno == EAGAIN || errno == EALREADY ||
                            errno == EINPROGRESS) ?
             -errno : tls_failed(connp, -errno);
    }

  /* It can wait before there is a connection, and after that */

  if (g_fake.nopen == 0)
    {
      if (must_wait(CONN_WANT_WRITE))
        {
          return -EAGAIN;
        }

      g_fake.nopen++;
      g_conn.lower = NULL;
      *connp       = g_fake.nohandle ? NULL : &g_conn;
    }

  if (must_wait(CONN_WANT_WRITE))
    {
      return -EINPROGRESS;
    }

  ret = begin(true);
  if (ret < 0)
    {
      return tls_failed(connp, ret);
    }

  note_host(hostname, port);
  ret = g_fake.strip ? skip_connect() : 0;
  return ret < 0 ? tls_failed(connp, ret) : 0;
}

static ssize_t tls_send(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR const void *buf, size_t len)
{
  if (g_conn.lower != NULL)
    {
      return webclient_conn_send(g_conn.lower, buf, len);
    }

  if (fails("tls_send"))
    {
      return -errno;
    }

  return must_wait(CONN_WANT_WRITE) ? -EAGAIN : put(buf, len);
}

static ssize_t tls_recv(FAR void *ctx,
                        FAR struct webclient_tls_connection *conn,
                        FAR void *buf, size_t len)
{
  if (g_conn.lower != NULL)
    {
      return webclient_conn_recv(g_conn.lower, buf, len);
    }

  if (fails("tls_recv"))
    {
      return -errno;
    }

  return must_wait(CONN_WANT_READ) ? -EAGAIN : get(buf, len);
}

static int tls_close(FAR void *ctx,
                     FAR struct webclient_tls_connection *conn)
{
  FAKE_CHECK(conn == (g_fake.nohandle ? NULL : &g_conn));
  FAKE_CHECK(g_fake.nopen == 1);
  if (g_conn.lower != NULL)
    {
      webclient_conn_close(g_conn.lower);
      webclient_conn_free(g_conn.lower);
    }
  else
    {
      g_fake.nopen--;
    }

  return 0;
}

static int tls_poll(FAR void *ctx, FAR struct webclient_tls_connection *conn,
                    FAR struct webclient_poll_info *info)
{
  FAKE_CHECK(conn == (g_fake.nopen == 0 ? NULL : &g_conn));
  info->fd    = g_fake.fd;
  info->flags = g_want;
  return 0;
}

static int tls_init(FAR void *ctx, FAR struct webclient_conn_s *lower,
                    FAR const char *hostname, unsigned int timeout,
                    FAR struct webclient_tls_connection **connp)
{
  int n = g_fake.nconnect - 1;

  if (fails("tls_init"))
    {
      return -errno;
    }

  FAKE_CHECK(lower->sockfd == g_fake.fd && !lower->tls);
  g_conn.lower     = lower;
  g_fake.tunnel[n] = g_fake.nsent[n];
  note_host(hostname, "");
  *connp = &g_conn;
  return 0;
}

const int g_fake_ncases = sizeof(g_fake_cases) / sizeof(g_fake_cases[0]);

const struct webclient_tls_ops g_fake_tls_ops =
{
  .connect         = tls_connect,
  .send            = tls_send,
  .recv            = tls_recv,
  .close           = tls_close,
  .get_poll_info   = tls_poll,
  .init_connection = tls_init,
};

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: fake_malloc, fake_calloc and fake_free
 ****************************************************************************/

FAR void *fake_malloc(size_t size)
{
  return add_block("malloc", size);
}

FAR void *fake_calloc(size_t n, size_t size)
{
  FAR void *mem = add_block("calloc", n * size);

  return mem == NULL ? NULL : memset(mem, 0, n * size);
}

void fake_free(FAR void *mem)
{
  if (mem != NULL)
    {
      FAR union block_u *block = (FAR union block_u *)mem - 1;

      g_fake.heap -= block->size;
      free(block);
    }
}

/****************************************************************************
 * Name: fake_snprintf
 *
 * Description:
 *   Only for one number.  The function of the C library can use more of the
 *   stack than all of the library.
 *
 ****************************************************************************/

int fake_snprintf(FAR char *buf, size_t size, FAR const char *format, ...)
{
  size_t number;
  size_t n = 0;
  size_t div = 1;
  va_list ap;

  va_start(ap, format);
  number = strcmp(format, "%zu") == 0 ? va_arg(ap, size_t) :
                                        va_arg(ap, unsigned int);
  va_end(ap);

  while (number / div > 9)
    {
      div *= 10;
    }

  for (; div > 0 && n + 1 < size; div /= 10)
    {
      buf[n++] = '0' + number / div % 10;
    }

  FAKE_CHECK(div == 0);
  buf[n] = '\0';
  return n;
}

/****************************************************************************
 * Name: fake_socket and the other functions of the network
 ****************************************************************************/

int fake_socket(int domain, int type, int protocol)
{
  if (fails("socket"))
    {
      return -1;
    }

  FAKE_CHECK(g_fake.nopen == 0);
  g_fake.nopen++;
  g_domain     = domain;
  g_connecting = false;
  g_nonblock   = false;
  memset(g_fake_timeouts, 0, sizeof(g_fake_timeouts));
  return g_fake.fd;
}

int fake_closefd(int fd)
{
  FAKE_CHECK(fd == g_fake.fd && g_fake.nopen == 1);
  g_fake.nopen--;
  return 0;
}

int fake_fcntl(int fd, int cmd, ...)
{
  int flags;
  va_list ap;

  FAKE_CHECK(fd == g_fake.fd && g_fake.nopen == 1);
  va_start(ap, cmd);
  flags = va_arg(ap, int);
  va_end(ap);

  if (fails(cmd == F_GETFL ? "fcntl(F_GETFL)" : "fcntl(F_SETFL)"))
    {
      return -1;
    }

  /* The flags can also be 0 */

  if (cmd == F_GETFL)
    {
      return g_fake.fd == 0 ? 0 : O_RDWR;
    }

  FAKE_CHECK(cmd == F_SETFL);
  FAKE_CHECK(flags == ((g_fake.fd == 0 ? 0 : O_RDWR) | O_NONBLOCK));
  g_nonblock = true;
  return 0;
}

int fake_setsockopt(int fd, int level, int option, FAR const void *value,
                    socklen_t len)
{
  FAR const struct timeval *tv = value;

  FAKE_CHECK(fd == g_fake.fd && g_fake.nopen == 1);
  FAKE_CHECK(len == sizeof(*tv) && level == SOL_SOCKET);
  FAKE_CHECK(option == SO_RCVTIMEO || option == SO_SNDTIMEO);
  FAKE_CHECK(tv->tv_sec == g_fake.timeout && tv->tv_usec == 0);
  g_fake_timeouts[option == SO_SNDTIMEO] = *tv;
  return fails("setsockopt") ? -1 : 0;
}

int fake_getsockopt(int fd, int level, int option, FAR void *value,
                    FAR socklen_t *len)
{
  int ret;

  FAKE_CHECK(fd == g_fake.fd && level == SOL_SOCKET);
  if (fails("getsockopt"))
    {
      return -1;
    }

  if (option != SO_ERROR)
    {
      FAKE_CHECK(option == SO_RCVTIMEO || option == SO_SNDTIMEO);
      FAKE_CHECK(*len == sizeof(struct timeval));
      memcpy(value, &g_fake_timeouts[option == SO_SNDTIMEO], *len);
      return 0;
    }

  /* The result of the connection */

  FAKE_CHECK(g_connecting && *len == sizeof(int));
  ret = fails("SO_ERROR") ? -errno : begin(false);
  if (ret == 0)
    {
      note_host(g_name, g_port);
    }

  g_connecting      = false;
  g_waiting         = false;
  *(FAR int *)value = -ret;
  return 0;
}

int fake_poll(FAR struct pollfd *fds, nfds_t nfds, int timeout)
{
  enum fake_op_e op = fds->events == POLLIN ? FAKE_RECV :
                      g_connecting ? FAKE_CONNECT : FAKE_SEND;
  uint64_t limit = timeout_of(&g_fake_timeouts[op != FAKE_RECV]);

  FAKE_CHECK(nfds == 1 && fds->fd == g_fake.fd && g_fake.nopen == 1);
  FAKE_CHECK(fds->events == POLLOUT || fds->events == POLLIN);

  /* What is left of the time since the operation began? */

  if (g_nonblock)
    {
      FAKE_CHECK(timeout == 0);
      limit = 0;
    }
  else if (limit == UINT64_MAX)
    {
      FAKE_CHECK(timeout == -1);
    }
  else
    {
      limit = g_since + limit - g_fake.clock;
      FAKE_CHECK(timeout == limit);
    }

  if (fails("poll"))
    {
      if (errno != ETIMEDOUT)
        {
          return -1;
        }

      /* No event in time.  Then errno has no meaning. */

      errno = EINTR;
      return 0;
    }

  if (g_nonblock && must_wait(CONN_WANT_WRITE))
    {
      return 0;
    }

  if (g_fake.early)
    {
      g_fake.early = false;
      return 1;
    }

  if (block(op, limit) == 0)
    {
      g_waiting = errno == EINTR;
      return g_waiting ? -1 : 0;
    }

  return 1;
}

int fake_clock_gettime(clockid_t clock, FAR struct timespec *ts)
{
  /* 32 bits for the milliseconds begin again at 0, now or in some time */

  uint64_t ms = g_fake.clock + UINT32_MAX + 1 - (g_nonblock ? 0 : 600);

  FAKE_CHECK(clock == CLOCK_MONOTONIC);
  ts->tv_sec  = ms / 1000;
  ts->tv_nsec = ms % 1000 * 1000000;
  return 0;
}

int fake_getaddrinfo(FAR const char *name, FAR const char *service,
                     FAR const struct addrinfo *hint,
                     FAR struct addrinfo **info)
{
  static struct sockaddr_in addr;
  static struct addrinfo result;

  /* Once for each connection */

  FAKE_CHECK(hint->ai_family == AF_INET && service == NULL);
  FAKE_CHECK(g_fake.nopen == 1 && !g_connecting && g_domain == PF_INET);
  if (fails("getaddrinfo"))
    {
      return EAI_NONAME;
    }

  g_name               = name;
  addr.sin_addr.s_addr = FAKE_ADDR;
  result.ai_addr       = (FAR struct sockaddr *)&addr;
  *info                = &result;
  g_ninfo++;
  return 0;
}

void fake_freeaddrinfo(FAR struct addrinfo *info)
{
  g_ninfo--;
}

int fake_connect(int fd, FAR const struct sockaddr *addr, socklen_t len)
{
  FAR const struct sockaddr_in *in = (FAR const struct sockaddr_in *)addr;
  static const char zero[sizeof(in->sin_zero)];
  int ret;

  FAKE_CHECK(fd == g_fake.fd && g_fake.nopen == 1 && !g_connecting);
#ifdef CONFIG_WEBCLIENT_NET_LOCAL
  if (g_domain == PF_LOCAL)
    {
      check_local(addr, len);
    }
  else
#endif
    {
      FAKE_CHECK(len == sizeof(*in) && in->sin_family == AF_INET);
      FAKE_CHECK(in->sin_addr.s_addr == FAKE_ADDR);
      FAKE_CHECK(memcmp(in->sin_zero, zero, sizeof(zero)) == 0);
    }

  if (fails("connect"))
    {
      return -1;
    }

  g_port[0] = '\0';
  if (g_domain == PF_INET)
    {
      fake_snprintf(g_port, sizeof(g_port), "%u", ntohs(in->sin_port));
    }

  g_since = g_fake.clock;

  /* The connection can go on after this function: without blocking, after a
   * signal, and also after the timeout
   */

  g_connecting = true;
  if (must_wait(CONN_WANT_WRITE))
    {
      g_waited = false;
      errno    = EINPROGRESS;
      return -1;
    }

  if (g_fake.interrupt)
    {
      errno = EINTR;
      return -1;
    }

  if (block(FAKE_CONNECT, timeout_of(&g_fake_timeouts[1])) == 0)
    {
      errno = errno == EAGAIN ? EINPROGRESS : errno;
      return -1;
    }

  g_connecting = false;
  ret          = begin(false);
  if (ret < 0)
    {
      errno = -ret;
      return -1;
    }

  note_host(g_name, g_port);
  return 0;
}

ssize_t fake_send(int fd, FAR const void *buf, size_t len, int flags)
{
  FAKE_CHECK(fd == g_fake.fd && flags == MSG_NOSIGNAL);
  if (fails("send"))
    {
      return -1;
    }

  return wait_for(FAKE_SEND) ? put(buf, len) : -1;
}

ssize_t fake_recv(int fd, FAR void *buf, size_t len, int flags)
{
  FAKE_CHECK(fd == g_fake.fd && flags == 0);
  if (fails("recv"))
    {
      return -1;
    }

  return wait_for(FAKE_RECV) ? get(buf, len) : -1;
}

/****************************************************************************
 * Name: fake_failed
 ****************************************************************************/

void fake_failed(FAR const char *file, int line, FAR const char *text)
{
  fprintf(stderr, "%s:%d: CHECK FAILED: %s\n", file, line, text);
  abort();
}

/****************************************************************************
 * Name: fake_reset
 *
 * Description:
 *   Begin a new test: nothing fails, and there are no answers.
 *
 ****************************************************************************/

void fake_reset(void)
{
  memset(&g_fake, 0, sizeof(g_fake));
  g_fake.fd       = 1000;
  g_fake.timeout  = CONFIG_WEBCLIENT_TIMEOUT;
  g_random        = 1;
  g_waited        = false;
  g_ninfo         = 0;
  g_connecting    = false;
  g_waiting       = false;
  g_nonblock      = false;
}

/****************************************************************************
 * Name: fake_answer
 *
 * Description:
 *   What the server sends on the next connection
 *
 ****************************************************************************/

void fake_answer(FAR const char *data, size_t len)
{
  FAKE_CHECK(g_fake.nanswers < FAKE_MAXANSWERS);
  g_fake.answers[g_fake.nanswers].data = data;
  g_fake.answers[g_fake.nanswers].len  = len;
  g_fake.nanswers++;
}

/****************************************************************************
 * Name: fake_check_end
 *
 * Description:
 *   After a request nothing may be left.
 *
 ****************************************************************************/

void fake_check_end(void)
{
  FAKE_CHECK(g_fake.nopen == 0);
  FAKE_CHECK(g_fake.heap == 0 && g_ninfo == 0);
}

/****************************************************************************
 * Name: fake_check_poll
 *
 * Description:
 *   After EAGAIN: is this what the last call has to wait for?  If it came
 *   from a callback, the connection has nothing to wait for.
 *
 ****************************************************************************/

void fake_check_poll(FAR struct webclient_context *ctx, bool callback)
{
  struct webclient_poll_info info;

  memset(&info, 0xa5, sizeof(info));
  FAKE_CHECK(webclient_get_poll_info(ctx, &info) == 0);
  FAKE_CHECK(info.fd == g_fake.fd);
  FAKE_CHECK(info.flags == (callback ? 0 : g_want));
}

/****************************************************************************
 * Name: fake_check_request
 *
 * Description:
 *   Is there a correct request (RFC 9112 3 and 5)?  A line has no control
 *   character, the target is one word, each header line has a name, the end
 *   is an empty line, and the body is as long as Content-Length says.
 *
 * Input Parameters:
 *   text     - What was sent
 *   len      - The length of it
 *   absolute - The target must be complete, as for a proxy
 *
 * Returned Value:
 *   The length of the header, with the empty line
 *
 ****************************************************************************/

size_t fake_check_request(FAR const char *text, size_t len, bool absolute)
{
  FAR const char *line = text;
  FAR const char *end = text + len;
  FAR const char *next;
  FAR const char *p;
  size_t body = 0;
  int nlines = 0;

  for (; ; line = next + 2, nlines++)
    {
      for (next = line; next < end && *next != '\r'; next++)
        {
          FAKE_CHECK((unsigned char)*next >= ' ' && *next != 0x7f);
        }

      FAKE_CHECK(end - next >= 2 && next[1] == '\n');
      if (next == line)
        {
          break;
        }

      if (nlines == 0)
        {
          /* Method, target and version, with one space between them */

          for (p = line; *p >= 'A' && *p <= 'Z'; p++)
            {
            }

          FAKE_CHECK(p > line && *p == ' ');
          p++;
          if (strncmp(line, "CONNECT ", 8) == 0)
            {
              FAKE_CHECK(memchr(p, ':', next - p) != NULL);
              FAKE_CHECK(memchr(p, '/', next - p - 9) == NULL);
            }
          else if (absolute)
            {
              FAKE_CHECK(strncmp(p, "http://", 7) == 0);
            }
          else
            {
              FAKE_CHECK(*p == '/');
            }

          for (; *p != ' '; p++)
            {
              FAKE_CHECK(p < next && *p != '#');
            }

          FAKE_CHECK(next - p == 9 && strncmp(p, " HTTP/1.", 8) == 0);
          FAKE_CHECK(p[8] == '0' || p[8] == '1');
        }
      else
        {
          for (p = line; *p != ':'; p++)
            {
              FAKE_CHECK(p < next && *p != ' ');
            }

          FAKE_CHECK(p > line);
          if (nlines == 1)
            {
              FAKE_CHECK(strncmp(line, "host: ", 6) == 0);
            }

          if (strncmp(line, "Content-Length: ", 16) == 0)
            {
              body = strtoul(line + 16, NULL, 10);
            }
        }
    }

  FAKE_CHECK(nlines > 0 && (size_t)(end - next - 2) == body);
  return next + 2 - text;
}

/****************************************************************************
 * Name: fake_case
 *
 * Description:
 *   Prepare the request of a case.
 *
 ****************************************************************************/

void fake_case(FAR const struct fake_case_s *c,
               FAR struct webclient_context *ctx)
{
  static char buffer[512];

  fake_reset();
  while (g_fake.nanswers < FAKE_MAXANSWERS &&
         c->answers[g_fake.nanswers] != NULL)
    {
      fake_answer(c->answers[g_fake.nanswers],
                  strlen(c->answers[g_fake.nanswers]));
    }

  webclient_set_defaults(ctx);
  ctx->protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
  ctx->url              = c->url;
  ctx->proxy            = c->proxy;
#ifdef CONFIG_WEBCLIENT_NET_LOCAL
  ctx->unix_socket_path = c->local;
#endif
  ctx->tls_ops          = &g_fake_tls_ops;
  ctx->buffer           = buffer;
  ctx->buflen           = sizeof(buffer);
}
