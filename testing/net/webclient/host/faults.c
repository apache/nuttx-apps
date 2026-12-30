/****************************************************************************
 * apps/testing/net/webclient/host/faults.c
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

/* Each call that can fail does so once: malloc(), the functions of the
 * network, and the ones of TLS.  The error comes back to the application,
 * or, if it is only an interruption, the request goes on.  Nothing stays:
 * no memory and no connection.  The same if the application aborts a request
 * at any place.  And signals do not change how long a request waits.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake.h"

/****************************************************************************
 * Private Types
 ****************************************************************************/

enum kind_e
{
  KIND_NORMAL,
  KIND_INTERRUPT,              /* connect() always has EINTR first */
  KIND_NONBLOCK,               /* With random pieces and pauses */
  KIND_NONBLOCK_BYTES,         /* Byte by byte, with all pauses */
  NKINDS
};

struct fault_s
{
  FAR const char *name;
  int error;
  int ret;                     /* What the application gets, 0: no error */
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* EAGAIN is the end of the timeout if the connection blocks.  Else it is no
 * error, and the same for EINPROGRESS and EALREADY of TLS.
 */

static const struct fault_s g_faults[] =
{
  { "malloc", ENOMEM, -ENOMEM },
  { "calloc", ENOMEM, -ENOMEM },
  { "socket", EMFILE, -EMFILE },
  { "fcntl(F_GETFL)", EIO, -EIO },
  { "fcntl(F_SETFL)", EIO, -EIO },
  { "setsockopt", EDOM, -EDOM },
  { "getaddrinfo", EIO, -EHOSTUNREACH },
  { "connect", ENETUNREACH, -ENETUNREACH },
  { "poll", EIO, -EIO },
  { "poll", EINTR, 0 },
  { "poll", ETIMEDOUT, -ETIMEDOUT },
  { "getsockopt", EIO, -EIO },
  { "SO_ERROR", ECONNREFUSED, -ECONNREFUSED },
  { "send", EPIPE, -EPIPE },
  { "send", EINTR, 0 },
  { "send", EAGAIN, -EAGAIN },
  { "recv", ECONNRESET, -ECONNRESET },
  { "recv", EINTR, 0 },
  { "recv", EAGAIN, -EAGAIN },
  { "tls_connect", EIO, -EIO },
  { "tls_connect", EAGAIN, -EAGAIN },
  { "tls_connect", EINPROGRESS, -EINPROGRESS },
  { "tls_connect", EALREADY, -EALREADY },
  { "tls_send", EPIPE, -EPIPE },
  { "tls_send", EAGAIN, -EAGAIN },
  { "tls_recv", EIO, -EIO },
  { "tls_recv", EAGAIN, -EAGAIN },
  { "tls_init", EACCES, -EACCES },
  { "tls_init", EAGAIN, -ENOTSUP },
  { "tls_init", EINPROGRESS, -ENOTSUP },
  { "tls_init", EALREADY, -ENOTSUP },
};

static char g_body[16];
static size_t g_nbody;
static FAR char *g_url;
static int g_failed;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: sink
 ****************************************************************************/

static int sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
                FAR void *arg)
{
  FAKE_CHECK(g_nbody + datend - offset < sizeof(g_body));
  memcpy(g_body + g_nbody, *buffer + offset, datend - offset);
  g_nbody += datend - offset;
  return 0;
}

/****************************************************************************
 * Name: begin
 *
 * Description:
 *   Prepare a request that is one of the four kinds.
 *
 ****************************************************************************/

static void begin(FAR const struct fake_case_s *c, enum kind_e kind,
                  FAR struct webclient_context *ctx)
{
  fake_case(c, ctx);
  g_url = strdup(c->url);
  FAKE_CHECK(g_url != NULL);
  ctx->url           = g_url;
  ctx->sink_callback = sink;
  g_nbody            = 0;
  memset(g_body, 0, sizeof(g_body));
  g_fake.interrupt   = kind == KIND_INTERRUPT;
  if (kind == KIND_NONBLOCK || kind == KIND_NONBLOCK_BYTES)
    {
      ctx->flags     |= WEBCLIENT_FLAG_NON_BLOCKING;
      g_fake.nonblock = true;

      /* 0 is also a descriptor */

      g_fake.fd       = kind == KIND_NONBLOCK ? 1000 : 0;
      g_fake.seed     = kind == KIND_NONBLOCK ? 7 : 1;
    }
}

/****************************************************************************
 * Name: perform
 *
 * Description:
 *   Do the request, but abort it after the number of EAGAIN in 'left'.
 *   After the first call the URL is not there any more.
 *
 ****************************************************************************/

static int perform(FAR struct webclient_context *ctx, FAR int *left)
{
  int ret;

  do
    {
      ret = webclient_perform(ctx);
      free(g_url);
      g_url    = NULL;
      ctx->url = NULL;
      if (ret == -EAGAIN && (ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0)
        {
          fake_check_poll(ctx, false);
          if ((*left)-- == 0)
            {
              webclient_abort(ctx);
              return ret;
            }
        }
    }
  while (ret == -EAGAIN && (ctx->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0);

  return ret;
}

/****************************************************************************
 * Name: good
 *
 * Description:
 *   The end that the case must have
 *
 ****************************************************************************/

static bool good(int ret, FAR const struct webclient_context *ctx)
{
  return ret == 0 && ctx->http_status == 200 && strcmp(g_body, "body") == 0;
}

/****************************************************************************
 * Name: goes_on
 *
 * Description:
 *   Does this error only mean that the connection is not ready yet?
 *   ETIMEDOUT is poll() without an event.
 *
 ****************************************************************************/

static bool goes_on(int ret, enum kind_e kind)
{
  return ret == 0 || (kind >= KIND_NONBLOCK &&
                      (ret == -EAGAIN || ret == -EINPROGRESS ||
                       ret == -EALREADY || ret == -ETIMEDOUT));
}

/****************************************************************************
 * Name: test_faults
 *
 * Description:
 *   Each call fails once, with each error that it can have.
 *
 * Returned Value:
 *   How many failures there were
 *
 ****************************************************************************/

static int test_faults(FAR const struct fake_case_s *c, enum kind_e kind)
{
  struct webclient_context ctx;
  int count = 0;
  int ncalls;
  int left;
  int ret;
  int call;
  int i;

  for (call = 1, ncalls = 1; call <= ncalls; call++)
    {
      FAR const char *name;

      /* Without a failure, for the name of this call */

      begin(c, kind, &ctx);
      left = INT_MAX;
      ret  = perform(&ctx, &left);
      fake_check_end();
      FAKE_CHECK(good(ret, &ctx) && g_fake.ncalls < FAKE_MAXCALLS);
      ncalls = g_fake.ncalls;
      name   = g_fake.calls[call - 1];

      /* Only the answer of a proxy to CONNECT is read byte for byte */

      FAKE_CHECK(kind != KIND_NORMAL || c->proxy != NULL || ncalls < 40);

      for (i = 0; i < sizeof(g_faults) / sizeof(g_faults[0]); i++)
        {
          FAR const struct fault_s *f = &g_faults[i];

          if (strcmp(f->name, name) != 0)
            {
              continue;
            }

          begin(c, kind, &ctx);
          g_fake.fail_call  = call;
          g_fake.fail_errno = f->error;
          left = INT_MAX;
          ret  = perform(&ctx, &left);
          fake_check_end();
          count++;

          if (goes_on(f->ret, kind) ? !good(ret, &ctx) : ret != f->ret)
            {
              printf("%s, kind %d: call %d, %s with errno %d: "
                     "returned %d, status %u\n", c->name, kind, call, name,
                     f->error, ret, ctx.http_status);
              g_failed++;
            }
        }

      FAKE_CHECK(count > 0);
    }

  return count;
}

/****************************************************************************
 * Name: test_aborts
 *
 * Description:
 *   Abort the request each time when it has to wait.
 *
 * Returned Value:
 *   How many aborts there were
 *
 ****************************************************************************/

static int test_aborts(FAR const struct fake_case_s *c, enum kind_e kind)
{
  struct webclient_context ctx;
  int count = 0;
  int left;
  int ret;

  do
    {
      begin(c, kind, &ctx);
      left = count++;
      ret  = perform(&ctx, &left);
      fake_check_end();
    }
  while (ret == -EAGAIN);

  FAKE_CHECK(good(ret, &ctx));
  return count - 1;
}

/****************************************************************************
 * Name: test_timeouts
 *
 * Description:
 *   Each call that can wait gets the timeout of the request.  0 is none.
 *
 ****************************************************************************/

static void test_timeouts(FAR const struct fake_case_s *c)
{
  struct webclient_context ctx;
  unsigned int timeout;
  int left = INT_MAX;
  int ret;

  for (timeout = 0; timeout < 3; timeout++)
    {
      begin(c, KIND_INTERRUPT, &ctx);
      ctx.timeout_sec = timeout;
      g_fake.timeout  = timeout;
      ret = perform(&ctx, &left);
      fake_check_end();
      FAKE_CHECK(good(ret, &ctx));
    }
}

/****************************************************************************
 * Name: test_signals
 *
 * Description:
 *   An operation that is ready only after some time, or never.  Signals come
 *   meanwhile, or not.  The timeout is for one operation, and exact.
 *
 ****************************************************************************/

static void test_signals(FAR const struct fake_case_s *c)
{
  static const uint32_t signals[] =
  {
    0, 300, 1, 999, 1000, 1001
  };

  static const unsigned int timeouts[] =
  {
    0, 3000000, INT_MAX / 1000, INT_MAX / 1000 - 1
  };

  struct webclient_context ctx;
  int left = INT_MAX;
  int ret;
  int op;
  int i;

  for (i = 0; i < 6; i++)
    {
      for (op = 0; op < FAKE_NOPS; op++)
        {
          /* Too late: never, or only a moment */

          begin(c, KIND_NORMAL, &ctx);
          g_fake.signals   = signals[i];
          g_fake.delay[op] = i % 2 == 0 ? FAKE_NEVER : 1001;
          g_fake.timeout   = 1;
          ctx.timeout_sec  = 1;
          ret = perform(&ctx, &left);
          fake_check_end();
          FAKE_CHECK(ret == (op == FAKE_CONNECT ? -ETIMEDOUT : -EAGAIN));
          FAKE_CHECK(g_fake.clock == 1000);

          /* In time, but all operations together need longer */

          begin(c, KIND_NORMAL, &ctx);
          g_fake.signals   = signals[i];
          g_fake.delay[FAKE_CONNECT] = 1000;
          g_fake.delay[FAKE_SEND]    = 1000;
          g_fake.delay[FAKE_RECV]    = 1000;
          g_fake.timeout   = 1;
          ctx.timeout_sec  = 1;
          ret = perform(&ctx, &left);
          fake_check_end();
          FAKE_CHECK(good(ret, &ctx) && g_fake.clock >= 3000);
        }

      /* No timeout, too long ones for poll(), and the longest one */

      for (op = 0; op < 4; op++)
        {
          begin(c, KIND_NORMAL, &ctx);
          g_fake.signals = signals[i];
          g_fake.delay[FAKE_CONNECT] = 5000;
          g_fake.delay[FAKE_SEND]    = 5000;
          g_fake.delay[FAKE_RECV]    = 5000;
          g_fake.timeout  = timeouts[op];
          ctx.timeout_sec = timeouts[op];
          ret = perform(&ctx, &left);
          fake_check_end();
          FAKE_CHECK(good(ret, &ctx) && g_fake.clock >= 15000);
        }
    }
}

/****************************************************************************
 * Name: test_early_poll
 *
 * Description:
 *   poll() says that send() or recv() can go on, but it has to wait again
 *   and gets another signal.  The time does not begin again.
 *
 ****************************************************************************/

static void test_early_poll(void)
{
  struct webclient_context ctx;
  int left = INT_MAX;
  int ret;
  int op;

  for (op = FAKE_SEND; op <= FAKE_RECV; op++)
    {
      begin(&g_fake_cases[0], KIND_NORMAL, &ctx);
      g_fake.early     = true;
      g_fake.signals   = 300;
      g_fake.delay[op] = FAKE_NEVER;
      g_fake.timeout   = 1;
      ctx.timeout_sec  = 1;
      ret = perform(&ctx, &left);
      fake_check_end();
      FAKE_CHECK(ret == -EAGAIN && g_fake.clock == 1000);
    }
}

/****************************************************************************
 * Name: test_short_timeouts
 *
 * Description:
 *   The application of a tunnel can set timeouts of its own.
 *
 ****************************************************************************/

static void test_short_timeouts(void)
{
  static const int us[] =
  {
    1, 1000, 1001, 2500, 999999
  };

  struct webclient_context ctx;
  struct webclient_conn_s conn;
  char byte = 'x';
  int i;

  for (i = 0; i < 5; i++)
    {
      int ms = (us[i] + 999) / 1000;

      begin(&g_fake_cases[0], KIND_NORMAL, &ctx);
      free(g_url);
      memset(&conn, 0, sizeof(conn));
      conn.sockfd = fake_socket(0, 0, 0);
      g_fake_timeouts[0].tv_usec = us[i];
      g_fake_timeouts[1].tv_sec  = 1;
      g_fake_timeouts[1].tv_usec = us[i];
      g_fake.delay[FAKE_RECV]    = FAKE_NEVER;
      g_fake.delay[FAKE_SEND]    = FAKE_NEVER;
      g_fake.signals             = 1;
      FAKE_CHECK(webclient_conn_recv(&conn, &byte, 1) == -EAGAIN);
      FAKE_CHECK(g_fake.clock == ms);
      FAKE_CHECK(webclient_conn_send(&conn, &byte, 1) == -EAGAIN);
      FAKE_CHECK(g_fake.clock == 1000 + 2 * ms);
      fake_closefd(conn.sockfd);
    }
}

/****************************************************************************
 * Name: test_no_handle
 *
 * Description:
 *   An implementation of TLS with only one connection can leave *connp as it
 *   is.  The connection is closed also then.
 *
 ****************************************************************************/

static void test_no_handle(void)
{
  struct webclient_context ctx;
  int left = INT_MAX;
  int ret;

  begin(&g_fake_cases[1], KIND_NORMAL, &ctx);
  g_fake.nohandle = true;
  ret = perform(&ctx, &left);
  fake_check_end();
  FAKE_CHECK(good(ret, &ctx) && g_fake.tls[0]);
}

/****************************************************************************
 * Name: test_connections
 *
 * Description:
 *   A connection is made once, no matter how often the application asks, and
 *   if the server refuses it the application gets this error.
 *
 ****************************************************************************/

static void test_connections(FAR const struct fake_case_s *c)
{
  struct webclient_context ctx;
  int left;
  int kind;
  int ret;

  for (kind = 0; kind < NKINDS; kind++)
    {
      begin(c, kind, &ctx);
      g_fake.nanswers = 0;
      left = INT_MAX;
      ret  = perform(&ctx, &left);
      fake_check_end();
      FAKE_CHECK(ret == -ECONNREFUSED && g_fake.nconnect == 0);
      FAKE_CHECK(kind != KIND_NONBLOCK_BYTES || left < INT_MAX);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int nfaults = 0;
  int naborts = 0;
  int kind;
  int i;

  for (i = 0; i < g_fake_ncases; i++)
    {
      for (kind = 0; kind < NKINDS; kind++)
        {
          nfaults += test_faults(&g_fake_cases[i], kind);
        }

      naborts += test_aborts(&g_fake_cases[i], KIND_NONBLOCK);
      naborts += test_aborts(&g_fake_cases[i], KIND_NONBLOCK_BYTES);
      test_timeouts(&g_fake_cases[i]);
      test_connections(&g_fake_cases[i]);
      if (strncmp(g_fake_cases[i].url, "http:", 5) == 0 ||
          g_fake_cases[i].proxy != NULL)
        {
          /* The first connection has a socket */

          test_signals(&g_fake_cases[i]);
        }
    }

  test_early_poll();
  test_short_timeouts();
  test_no_handle();

  printf("%d failures, %d with a wrong result, and %d aborts\n", nfaults,
         g_failed, naborts);
  return g_failed == 0 ? 0 : 1;
}
