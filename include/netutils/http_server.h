/****************************************************************************
 * apps/include/netutils/http_server.h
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

#ifndef __APPS_INCLUDE_NETUTILS_HTTP_SERVER_H
#define __APPS_INCLUDE_NETUTILS_HTTP_SERVER_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The methods of a resource.  HEAD needs no bit: the server answers it as
 * GET, without the body.
 */

#define HTTP_GET    (1 << 0)
#define HTTP_POST   (1 << 1)
#define HTTP_PUT    (1 << 2)
#define HTTP_DELETE (1 << 3)
#define HTTP_SOCKET (1 << 4)  /* Used by HTTP_WEBSOCKET() */

/* Entries of the table of resources.  A path that ends with '*' matches all
 * the paths that start with what is before it.  The first match is used.
 *
 * HTTP_STATIC:  An array of constant data, such as a page in flash.  All of
 *               it is sent from where it is, with no copy in RAM.
 * HTTP_DYNAMIC: Requests handled by a callback of the application.
 * HTTP_FS:      The files of a directory.  The path must end with '*', and
 *               what it matches is the name of the file.  It needs
 *               CONFIG_NETUTILS_HTTPSERVER_FS.
 * HTTP_WEBSOCKET: Messages in both directions, up to the close, handled by a
 *               callback.  It needs CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET.
 */

#define HTTP_STATIC(p, d, t, e) \
  { .path = (p), .type = (t), .encoding = (e), .data = (d), \
    .len = sizeof(d), .methods = HTTP_GET }

#define HTTP_DYNAMIC(p, m, h, a) \
  { .path = (p), .handler = (h), .arg = (a), .methods = (m) }

#define HTTP_FS(p, d) \
  HTTP_DYNAMIC(p, HTTP_GET, http_fs_handler, (FAR void *)(d))

#define HTTP_WEBSOCKET(p, h, a) \
  HTTP_DYNAMIC(p, HTTP_GET | HTTP_SOCKET, h, a)

/****************************************************************************
 * Public Types
 ****************************************************************************/

/* Why a handler is called.  After the first call for a request, the last one
 * is always HTTP_EVENT_COMPLETE or HTTP_EVENT_ABORTED.
 */

enum http_event_e
{
  HTTP_EVENT_MORE = 0,     /* A part of the body.  There is more to come. */
  HTTP_EVENT_FINAL,        /* The last part of the body, which can be empty.
                            * Now the handler gives the response.  If it
                            * sets 'more', this event is repeated, with no
                            * data, for the next part of the response.
                            */
  HTTP_EVENT_COMPLETE,     /* The response was sent */
  HTTP_EVENT_ABORTED,      /* The connection or the handler failed */

  /* Only for a WebSocket.  There, MORE and FINAL are parts of a message from
   * the client, and COMPLETE means that the client closed the WebSocket.  In
   * MORE, FINAL and READY the handler can give a whole message to send, in
   * body and len.
   */

  HTTP_EVENT_OPEN,         /* The first event.  The handler can refuse the
                            * client, set request->fd, and set 'more'.
                            */
  HTTP_EVENT_READY         /* There is data in request->fd or, after the
                            * handler set 'more', a message can be sent
                            */
};

struct http_request_s
{
  FAR const char *path;    /* The decoded path, without the query */
  FAR const char *name;    /* What the '*' of the resource matched, or "" */
  FAR const char *query;   /* What is after the '?', not decoded, or "" */
  FAR const void *data;    /* This part of the body */
  size_t len;              /* The length of this part */
  uintmax_t total;         /* The length of the whole body */
  FAR void *arg;           /* From the table of resources */
  FAR void *priv;          /* For the handler.  NULL in a new request. */
  uint8_t method;          /* HTTP_GET, HTTP_POST, ... */
#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET
  bool text;               /* The type of the message: text or binary */
#endif
  int fd;                  /* For the handler, which opens and closes it.
                            * -1 in a new request.  With a WebSocket, the
                            * server polls it.
                            */
};

struct http_response_s
{
  uint16_t status;          /* 200 by default */
  bool more;                /* There is another part after this one */
#ifdef CONFIG_NETUTILS_HTTPSERVER_WEBSOCKET
  bool text;                /* The type of the message: text or binary */
#endif
  FAR const char *type;     /* The type of the content, or NULL */
  FAR const char *headers;  /* Other headers, each one with its CR LF */
  FAR const void *body;     /* This part.  It must be valid up to the next
                             * event of the same request.
                             */
  size_t len;               /* The length of this part.  Zero: the end. */
  uintmax_t total;          /* With the first part, if there are more: the
                             * length of all of them, or 0 if it is not
                             * known.  What is after it is not sent and, if
                             * the parts end before it, the connection is
                             * closed.
                             */
  FAR char *buffer;         /* Memory that the handler can use for body */
  size_t buflen;            /* The size of this memory */
};

/* The handler of a dynamic resource
 *
 * The server calls it in the thread of http_server_poll(), so while it runs
 * the other clients wait.
 *
 * Returned Value:
 *   Zero (OK) on success.  A positive value is an HTTP status, 400 or
 *   larger, to refuse the request at any time, even before the whole body
 *   is received.  A negated errno value is the same as the status 500.
 *
 *   After HTTP_EVENT_OPEN, a value other than zero closes the WebSocket.  A
 *   positive one is the code for the client, such as 1000 for a normal end.
 */

typedef CODE int (*http_handler_t)(FAR struct http_request_s *request,
                                   enum http_event_e event,
                                   FAR struct http_response_s *response);

struct http_resource_s
{
  FAR const char *path;
  FAR const char *type;     /* Only for constant data */
  FAR const char *encoding; /* Only for constant data: "gzip" or NULL */
  FAR const void *data;
  size_t len;
  http_handler_t handler;   /* NULL for constant data */
  FAR void *arg;
  uint8_t methods;
};

/* The certificate of a server, and its private key.  Each one is DER or,
 * with CONFIG_MBEDTLS_PEM_PARSE_C, PEM.  With PEM, the length includes the
 * null character at the end, and there can be other certificates of the
 * chain after the first one.
 */

struct http_tls_config_s
{
  FAR const void *cert;
  size_t certlen;
  FAR const void *key;
  size_t keylen;
};

struct http_server_config_s
{
  FAR const struct http_resource_s *resources;
  size_t nresources;
  uint16_t port;            /* In host byte order.  0: any free port. */

#ifdef CONFIG_NETUTILS_HTTPSERVER_TLS
  /* If it is not NULL, the server is HTTPS */

  FAR const struct http_tls_config_s *tls;
#endif

  /* If it is not NULL, it is called with each header of a request, and then
   * with NULL, before the resource is used.  A value other than zero is the
   * HTTP status, such as 401, to refuse the request.
   */

  CODE int (*header)(FAR struct http_request_s *request,
                     FAR const char *header);

#ifndef CONFIG_DISABLE_ALL_SIGNALS
  /* If it is not NULL, it is the signal mask while the server waits, as in
   * ppoll().  A signal that interrupts a send() closes the connection, so
   * block the signals in use, and only accept them here.
   */

  FAR const sigset_t *waitmask;
#endif
};

struct http_server_s;       /* The state of a server */

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef __cplusplus
extern "C"
{
#endif

/****************************************************************************
 * Name: http_server_open
 *
 * Description:
 *   Create a server.  All its memory is allocated here, except the one of
 *   TLS for each client.
 *
 * Input Parameters:
 *   config - The configuration.  It must be valid up to the close.
 *   server - The location to return the server
 *
 * Returned Value:
 *   Zero (OK) on success; a negated errno value on failure.
 *
 ****************************************************************************/

int http_server_open(FAR const struct http_server_config_s *config,
                     FAR struct http_server_s **server);

/****************************************************************************
 * Name: http_server_port
 *
 * Description:
 *   Get the port of a server, or a negated errno value.
 *
 ****************************************************************************/

int http_server_port(FAR struct http_server_s *server);

/****************************************************************************
 * Name: http_server_poll
 *
 * Description:
 *   Wait for the clients, and serve them.  Call it in a loop, always from
 *   the same thread.
 *
 * Input Parameters:
 *   server  - The server
 *   timeout - The longest time to wait, in milliseconds, or -1
 *
 * Returned Value:
 *   Zero (OK) on success; a negated errno value on failure.
 *
 ****************************************************************************/

int http_server_poll(FAR struct http_server_s *server, int timeout);

/****************************************************************************
 * Name: http_server_close
 *
 * Description:
 *   Close the connections and free the server.
 *
 ****************************************************************************/

void http_server_close(FAR struct http_server_s *server);

/****************************************************************************
 * Name: http_fs_handler
 *
 * Description:
 *   The handler of HTTP_FS().  An application can also call it from a
 *   handler of its own, for example to change the response.
 *
 *   The file stays open during the response.  It is read in parts of the
 *   size of the memory of a handler, so a larger buffer makes it faster: see
 *   CONFIG_NETUTILS_HTTPSERVER_BUFSIZE.
 *
 ****************************************************************************/

int http_fs_handler(FAR struct http_request_s *request,
                    enum http_event_e event,
                    FAR struct http_response_s *response);

#ifdef __cplusplus
}
#endif

#endif /* __APPS_INCLUDE_NETUTILS_HTTP_SERVER_H */
