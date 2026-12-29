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

/* Entries of the table of resources.  A path that ends with '*' matches all
 * the paths that start with what is before it.  The first match is used.
 *
 * HTTP_STATIC:  An array of constant data, such as a page in flash.  All of
 *               it is sent from where it is, with no copy in RAM.
 * HTTP_DYNAMIC: Requests handled by a callback of the application.
 */

#define HTTP_STATIC(p, d, t, e) \
  { .path = (p), .type = (t), .encoding = (e), .data = (d), \
    .len = sizeof(d), .methods = HTTP_GET }

#define HTTP_DYNAMIC(p, m, h, a) \
  { .path = (p), .handler = (h), .arg = (a), .methods = (m) }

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
  HTTP_EVENT_ABORTED       /* The connection or the handler failed */
};

struct http_request_s
{
  FAR const char *path;    /* The decoded path, without the query */
  FAR const char *query;   /* What is after the '?', not decoded, or "" */
  FAR const void *data;    /* This part of the body */
  size_t len;              /* The length of this part */
  uintmax_t total;         /* The length of the whole body */
  FAR void *arg;           /* From the table of resources */
  FAR void *priv;          /* For the handler.  NULL in a new request. */
  uint8_t method;          /* HTTP_GET, HTTP_POST, ... */
};

struct http_response_s
{
  uint16_t status;          /* 200 by default */
  bool more;                /* There is another part after this one */
  FAR const char *type;     /* The type of the content, or NULL */
  FAR const char *headers;  /* Other headers, each one with its CR LF */
  FAR const void *body;     /* This part.  It must be valid up to the next
                             * event of the same request.
                             */
  size_t len;               /* The length of this part.  Zero: the end. */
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

struct http_server_config_s
{
  FAR const struct http_resource_s *resources;
  size_t nresources;
  uint16_t port;            /* In host byte order.  0: any free port. */

  /* If it is not NULL, it is called with each header of a request, and then
   * with NULL, before the resource is used.  A value other than zero is the
   * HTTP status, such as 401, to refuse the request.
   */

  CODE int (*header)(FAR struct http_request_s *request,
                     FAR const char *header);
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
 *   Create a server.  All its memory is allocated here.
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

#ifdef __cplusplus
}
#endif

#endif /* __APPS_INCLUDE_NETUTILS_HTTP_SERVER_H */
