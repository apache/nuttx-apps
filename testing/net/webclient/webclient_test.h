/****************************************************************************
 * apps/testing/net/webclient/webclient_test.h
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

#ifndef __APPS_TESTING_NET_WEBCLIENT_WEBCLIENT_TEST_H
#define __APPS_TESTING_NET_WEBCLIENT_WEBCLIENT_TEST_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/socket.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "netutils/webclient.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* An answer of the server, as a string literal.  Then the server closes the
 * connection.  With WCT_ANSWER_END, the library gets this error instead.
 */

#define WCT_ANSWER(s)        { (s), sizeof(s) - 1, 0 }
#define WCT_ANSWER_END(s, e) { (s), sizeof(s) - 1, (e) }

/* The server does not close the connection, so that a read of the library
 * takes too long.  TLS layers return ETIMEDOUT for this.
 */

#define WCT_KEEP_OPEN        (-ETIMEDOUT)

/* Only for the server with real sockets: the next answer is for one more
 * request on the same connection (a tunnel).
 */

#define WCT_SAME_CONNECTION  1

#define WCT_MAXANSWERS       3
#define WCT_NOWHERE          SIZE_MAX

/* All cuts and changes of an answer, or only each n-th one */

#ifdef CONFIG_TESTING_WEBCLIENT_FULL
#  define WCT_STEP(n)        1
#  define WCT_NEAR           32
#else
#  define WCT_STEP(n)        (n)
#  define WCT_NEAR           4
#endif

/* The first statement of a test that needs a proxy */

#ifdef CONFIG_WEBCLIENT_PROXY
#  define WCT_NEEDS_PROXY()
#else
#  define WCT_NEEDS_PROXY()  skip()
#endif

/* The same for redirections */

#ifdef CONFIG_WEBCLIENT_MAXREDIRECT
#  define WCT_MAX_REDIRECT   CONFIG_WEBCLIENT_MAXREDIRECT
#else
#  define WCT_MAX_REDIRECT   50
#endif

#if WCT_MAX_REDIRECT > 0
#  define WCT_NEEDS_REDIRECT()
#else
#  define WCT_NEEDS_REDIRECT() skip()
#endif

/* The same for the other options.  The scripted connection is in the place
 * of TLS, so it needs that too.
 */

#ifdef CONFIG_WEBCLIENT_TLS
#  define WCT_NEEDS_TLS()
#else
#  define WCT_NEEDS_TLS()    skip()
#endif

#ifdef CONFIG_WEBCLIENT_NONBLOCKING
#  define WCT_NEEDS_NONBLOCKING()
#  define WCT_NON_BLOCKING   WEBCLIENT_FLAG_NON_BLOCKING
#else
#  define WCT_NEEDS_NONBLOCKING() skip()
#  define WCT_NON_BLOCKING   0
#endif

#ifdef CONFIG_WEBCLIENT_UPLOAD
#  define WCT_NEEDS_UPLOAD()
#  define WCT_BODYLEN(len)   (len)
#else
#  define WCT_NEEDS_UPLOAD() skip()
#  define WCT_BODYLEN(len)   0
#endif

/* Flags of struct wct_case_s */

#define WCT_HTTP_1_0         (1 << 0) /* The request is HTTP/1.0 */

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct wct_answer_s
{
  FAR const char *data;
  size_t len;
  int end;                    /* 0, a negated errno, or WCT_ constant */
};

/* A connection that follows a script.  The first part tells what happens,
 * the second one keeps what the library did.
 */

struct wct_script_s
{
  FAR const struct wct_answer_s *answers;
  int nanswers;
  bool repeat;                /* The last answer is for all others too */
  size_t piece;               /* Most bytes for each read, 0: no limit */
  size_t sendpiece;           /* Most bytes for each write, 0: no limit */
  size_t split;               /* A read never crosses this offset */
  size_t pause;               /* EAGAIN once at this offset */
  bool nonblock;              /* EAGAIN before everything */
  int fail_connection;        /* The errors are only for this one, from 1 */
  int connect_error;          /* 0 or a negated errno */
  int connect_later;          /* The connection is there, but not ready */
  int send_error;             /* The same, after send_error_at bytes */
  size_t send_error_at;

  int nconnect;
  int nclose;
  int nmisuse;                /* Calls after an error or close, or with the
                               * connection of another script
                               */
  bool waited;                /* EAGAIN was already returned */
  bool in_callback;           /* The last EAGAIN is from a callback */
  FAR void *pending;          /* The connection that is not ready */
  unsigned int timeout;       /* What connect() got */

  /* The last connection, as HOST:PORT, and the last request */

  char last[CONFIG_WEBCLIENT_MAXHOSTNAME + 160];
  char request[CONFIG_WEBCLIENT_MAXHOSTNAME + CONFIG_WEBCLIENT_MAXFILENAME +
               1600];
  size_t requestlen;

  /* The header lines, '\n' after each one */

  char headers[CONFIG_WEBCLIENT_MAXHTTPLINE + 1024];
  size_t headerslen;
  int nheaders;
  int ntruncated;
  char body[1024];            /* The begin of the body of the answers */
  size_t bodylen;             /* All of it */
  char reason[32];

  /* All events in their order.  How the answer was split does not change
   * it.  The hash is also over what does not fit in the text.
   */

  char events[4096];
  size_t eventslen;
  uint32_t hash;
  char lastevent;
};

/* What is expected.  A NULL is not checked. */

struct wct_expect_s
{
  int ret;
  unsigned int status;
  FAR const char *body;
  int nconnect;
  FAR const char *last;       /* The last request: HOST:PORT METHOD PATH */
};

struct wct_case_s
{
  FAR const char *name;
  int flags;
  FAR const char *url;
  struct wct_answer_s answers[WCT_MAXANSWERS];
  struct wct_expect_s want;
  FAR const char *method;     /* NULL: GET */
  FAR const char *post;       /* NULL: no body */
  FAR const char *header;     /* NULL: no header of the application */
};

/* A server with real sockets, on 127.0.0.1 */

struct wct_server_s
{
  FAR const struct wct_answer_s *answers;
  int nanswers;
  size_t piece;
  int listenfd;
  struct sockaddr_storage addr;
  socklen_t addrlen;
  uint16_t port;
  pthread_t thread;
  volatile bool stop;
  int naccept;
  int error;                  /* The errno of the server itself */
  char requests[2048];        /* All of them, one after the other */
  size_t requestslen;
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

extern const struct webclient_tls_ops g_wct_tls_ops;
extern const struct wct_case_s g_wct_cases[];
extern const int g_wct_ncases;
extern const struct wct_case_s g_wct_framing_cases[];
extern const int g_wct_nframing_cases;

/****************************************************************************
 * Inline Functions
 ****************************************************************************/

/****************************************************************************
 * Name: wct_next_length
 *
 * Description:
 *   The next length for a loop over all lengths.  If a line can be long, or
 *   without CONFIG_TESTING_WEBCLIENT_FULL, there are only the short ones,
 *   the ones around this limit and the ones around two times the limit: all
 *   of them would take many minutes on a small device.
 *
 ****************************************************************************/

static inline size_t wct_next_length(size_t len)
{
  const size_t max = CONFIG_WEBCLIENT_MAXHTTPLINE;

  len++;
  if (max > 512 || WCT_STEP(2) != 1)
    {
      if (len > 2 * WCT_NEAR && len < max - WCT_NEAR)
        {
          len = max - WCT_NEAR;
        }
      else if (len > max + WCT_NEAR && len < 2 * max - WCT_NEAR)
        {
          len = 2 * max - WCT_NEAR;
        }
    }

  return len;
}

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* webclient_script.c */

void wct_script_init(FAR struct wct_script_s *script,
                     FAR const struct wct_answer_s *answers, int nanswers);
void wct_prepare(FAR struct webclient_context *ctx,
                 FAR struct wct_script_s *script, FAR char *buffer,
                 int buflen);
int wct_perform(FAR struct webclient_context *ctx,
                FAR struct wct_script_s *script);
int wct_sink(FAR char **buffer, int offset, int datend, FAR int *buflen,
             FAR void *arg);
int wct_run_case(FAR const struct wct_case_s *c,
                 FAR struct wct_script_s *script,
                 FAR struct webclient_context *ctx);
void wct_test_case(FAR const struct wct_case_s *c);

/* webclient_server.c */

int wct_wait(FAR struct webclient_context *ctx, int timeout);
void wct_server_start(FAR struct wct_server_s *server,
                      FAR const struct wct_answer_s *answers, int nanswers);
#ifdef CONFIG_WEBCLIENT_NET_LOCAL
void wct_server_start_local(FAR struct wct_server_s *server,
                            FAR const struct wct_answer_s *answers,
                            int nanswers, FAR const char *path);
#endif
void wct_server_stop(FAR struct wct_server_s *server);

/* webclient_protocol.c */

int wct_protocol_tests(void);

/* webclient_units.c */

int wct_unit_tests(void);

#endif /* __APPS_TESTING_NET_WEBCLIENT_WEBCLIENT_TEST_H */
