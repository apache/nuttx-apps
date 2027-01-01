/****************************************************************************
 * apps/netutils/webclient_ng/webclient_internal.h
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

#ifndef __APPS_NETUTILS_WEBCLIENT_NG_WEBCLIENT_INTERNAL_H
#define __APPS_NETUTILS_WEBCLIENT_NG_WEBCLIENT_INTERNAL_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "netutils/webclient.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The same limits as in Kconfig: there is a place for the line
 * "Transfer-Encoding: chunked", for each IPv4 address and for the path "/".
 */

#if CONFIG_WEBCLIENT_MAXHTTPLINE < 28
#  error CONFIG_WEBCLIENT_MAXHTTPLINE is too small
#endif

#if CONFIG_WEBCLIENT_MAXHOSTNAME < 16
#  error CONFIG_WEBCLIENT_MAXHOSTNAME is too small
#endif

#if CONFIG_WEBCLIENT_MAXFILENAME < 2
#  error CONFIG_WEBCLIENT_MAXFILENAME is too small
#endif

/* The request of the answer, for webclient_parser_init().  It decides if
 * there can be a body.
 */

#define WEBCLIENT_PARSER_HEAD    (1 << 0) /* The method was HEAD */
#define WEBCLIENT_PARSER_CONNECT (1 << 1) /* The method was CONNECT */

#ifndef CONFIG_WEBCLIENT_MAXREDIRECT
/* The default value 50 is taken from curl's --max-redirs option. */
#  define CONFIG_WEBCLIENT_MAXREDIRECT 50
#endif

/* Without redirections there is only the server and the method of the
 * application.
 */

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
#  define WGET_OTHER_SERVER(ws) ((ws)->other_server)
#  define WGET_USE_GET(ws)      ((ws)->use_get)
#else
#  define WGET_OTHER_SERVER(ws) false
#  define WGET_USE_GET(ws)      false
#endif

/* The same for the other options: without one of them this is a constant,
 * and the compiler leaves out the code.
 */

#ifdef CONFIG_WEBCLIENT_TLS
#  define WGET_TLS(conn)        ((conn)->tls)
#else
#  define WGET_TLS(conn)        false
#endif

#ifdef CONFIG_WEBCLIENT_NONBLOCKING
#  define WGET_NONBLOCKING(ctx) \
     (((ctx)->flags & WEBCLIENT_FLAG_NON_BLOCKING) != 0)
#else
#  define WGET_NONBLOCKING(ctx) false
#endif

/* https through a proxy needs TLS in a tunnel */

#if defined(CONFIG_WEBCLIENT_PROXY) && defined(CONFIG_WEBCLIENT_TLS)
#  define WGET_HAVE_TLS_TUNNEL  1
#  define WGET_CONNECT_PROXY(ws) ((ws)->connect_proxy)
#else
#  define WGET_CONNECT_PROXY(ws) false
#endif

/* The following CONN_ flags are for conn::flags.
 */

#define CONN_WANT_READ  WEBCLIENT_POLL_INFO_WANT_READ
#define CONN_WANT_WRITE WEBCLIENT_POLL_INFO_WANT_WRITE

/****************************************************************************
 * Public Types
 ****************************************************************************/

enum webclient_event_e
{
  WEBCLIENT_EVENT_NONE,        /* All data is used, more is needed */
  WEBCLIENT_EVENT_STATUS,      /* The status line of the final answer */
  WEBCLIENT_EVENT_HEADER,      /* A header line */
  WEBCLIENT_EVENT_HEADERS_END, /* No more header lines */
  WEBCLIENT_EVENT_BODY,        /* A part of the body */
  WEBCLIENT_EVENT_END          /* The answer is complete */
};

/* What webclient_parser_next() found.  The strings are in the parser, and
 * stay until the next call.  The caller can change the value of a header.
 * The bytes of a body are in the data of the caller.
 */

struct webclient_event_s
{
  enum webclient_event_e type;
  unsigned int status;         /* STATUS: from 100 to 999 */

  /* STATUS and HEADER: the complete line, BODY: the bytes */

  FAR const char *data;
  size_t len;

  /* STATUS: the value is the reason, until the end of the line.
   *
   * HEADER: the line begins with the name.  The value has no spaces around
   * it.  It is a part of the line, so 'valuelen' tells where it ends.
   */

  size_t namelen;
  FAR char *value;
  size_t valuelen;
  bool truncated;              /* The line was too long, its end is lost */
  bool chunked;                /* BODY: more lines can follow the bytes */
};

/* A parser for one answer.  Only webclient_parser.c uses the members. */

struct webclient_parser_s
{
  uintmax_t left;              /* What is missing of the body or chunk */
#if CONFIG_WEBCLIENT_MAXHEADERS > 0
  uint32_t nheader;            /* Bytes of lines without any body */
#endif
  int error;                   /* The first error, it stays */
  size_t len;                  /* Bytes in 'line' */
  uint8_t state;
  uint8_t flags;
  bool cr;                     /* The last byte was a CR */
  bool truncated;              /* 'line' has only the begin of the line */
  char line[CONFIG_WEBCLIENT_MAXHTTPLINE];
};

/* A server or a proxy */

struct wget_server_s
{
  uint16_t port;
  bool https;
  char hostname[CONFIG_WEBCLIENT_MAXHOSTNAME];
};

/* The state of webclient_perform() */

enum webclient_state_e
{
  WEBCLIENT_STATE_START,       /* Begin with a new connection */
  WEBCLIENT_STATE_CONNECT,     /* Connect to the server or to the proxy */
  WEBCLIENT_STATE_TUNNEL,      /* Begin TLS in a tunnel through the proxy */
  WEBCLIENT_STATE_REQUEST,     /* Write the request line and the headers */
  WEBCLIENT_STATE_SEND,        /* Send them, and the body */
  WEBCLIENT_STATE_RECEIVE,     /* The only one that gets data */
  WEBCLIENT_STATE_REDIRECT,    /* Leave this connection for another one */
  WEBCLIENT_STATE_DONE,
  WEBCLIENT_STATE_TUNNEL_ESTABLISHED
};

struct wget_s
{
  uint8_t state;               /* enum webclient_state_e */
  bool need_conn_close;
  bool connecting;             /* connect() has begun, and can go on */
  bool connect_proxy;          /* This is the CONNECT request for a tunnel */
  bool got_location;           /* There was a Location header */

#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
  bool other_server;           /* A redirection has left the first server */
  bool use_get;                /* After a 303: GET, and no body */
  unsigned int nredirect;
#endif

  FAR struct webclient_conn_s *conn;

  /* The path and the query, behind the first '/'.  This is a part of the URL
   * of the application, or of 'filename' after a redirection, and without
   * blocking.  'filename' has CONFIG_WEBCLIENT_MAXFILENAME bytes, and is
   * NULL if it is not used.
   */

  FAR const char *path;
  FAR char *filename;

  /* The buffer of the application, and the data in it that the parser has
   * not used yet
   */

  FAR char *buffer;
  int buflen;
  int offset;
  int datend;

  /* What to send next, and how much of the body comes after it */

  FAR const char *send_data;
  size_t send_len;
  size_t body_left;

  /* The parser of the answer.  The event stays until it is handled: if a
   * callback returns -EAGAIN, the next call gives it the same data.
   */

  struct webclient_event_s event;
  struct webclient_parser_s parser;

  /* The server of the URL, and if there is a proxy this is the second one */

  struct wget_server_s server[];
};

/****************************************************************************
 * Inline Functions
 ****************************************************************************/

/* With this result the next call of webclient_perform() goes on */

static inline bool wget_waits(FAR const struct webclient_context *ctx,
                              int ret)
{
  return WGET_NONBLOCKING(ctx) &&
         (ret == -EAGAIN || ret == -EINPROGRESS || ret == -EALREADY);
}

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* webclient_conn.c */

int webclient_open_socket(FAR const struct webclient_context *ctx,
                          FAR struct wget_s *ws);
int webclient_connect(FAR const struct webclient_context *ctx,
                      FAR struct wget_s *ws);
#ifdef WGET_HAVE_TLS_TUNNEL
int webclient_connect_tunnel(FAR const struct webclient_context *ctx,
                             FAR struct wget_s *ws);
#endif

/* webclient_parser.c */

void webclient_parser_init(FAR struct webclient_parser_s *p,
                           unsigned int flags);
int webclient_parser_next(FAR struct webclient_parser_s *p,
                          FAR const char *data, size_t len,
                          FAR size_t *used,
                          FAR struct webclient_event_s *ev);
int webclient_parser_eof(FAR const struct webclient_parser_s *p);
bool webclient_header_is(FAR const char *line, FAR const char *name);

/* webclient_request.c */

int webclient_write_request(FAR const struct webclient_context *ctx,
                            FAR struct wget_s *ws);

/* webclient_url.c */

int webclient_parse_url(FAR const char *url,
                        FAR struct wget_server_s *server,
                        FAR const char **path, FAR bool *other_server);
#ifdef CONFIG_WEBCLIENT_PROXY
int webclient_parse_proxy(FAR const char *url,
                          FAR struct wget_server_s *proxy);
#endif
int webclient_copy_path(FAR char *dest, size_t size, FAR const char *src);
#if CONFIG_WEBCLIENT_MAXREDIRECT > 0
int webclient_follow_location(FAR const char *location,
                              FAR struct wget_server_s *server,
                              FAR char *filename, FAR bool *other_server);
#endif

#endif /* __APPS_NETUTILS_WEBCLIENT_NG_WEBCLIENT_INTERNAL_H */
