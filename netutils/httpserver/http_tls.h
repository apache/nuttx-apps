/****************************************************************************
 * apps/netutils/httpserver/http_tls.h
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

#ifndef __APPS_NETUTILS_HTTPSERVER_HTTP_TLS_H
#define __APPS_NETUTILS_HTTPSERVER_HTTP_TLS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <sys/types.h>

#include <stdbool.h>
#include <stddef.h>

#include "netutils/http_server.h"

#ifdef CONFIG_NETUTILS_HTTPSERVER_TLS

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct http_tls_s;              /* What all the connections share */
struct mbedtls_ssl_context;     /* The TLS of a connection */

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: http_tls_open
 *
 * Description:
 *   Prepare the certificate, the key and the random numbers.
 *
 * Returned Value:
 *   Zero (OK) on success; a negated errno value on failure: -EINVAL if the
 *   certificate or the key are not valid, or are not a pair.
 *
 ****************************************************************************/

int http_tls_open(FAR const struct http_tls_config_s *config,
                  FAR struct http_tls_s **tls);

/****************************************************************************
 * Name: http_tls_close
 *
 * Description:
 *   Free what http_tls_open() allocated.  All the connections must be free.
 *
 ****************************************************************************/

void http_tls_close(FAR struct http_tls_s *tls);

/****************************************************************************
 * Name: http_tls_new
 *
 * Description:
 *   Allocate the TLS of a new connection.
 *
 * Returned Value:
 *   NULL if there is no memory.
 *
 ****************************************************************************/

FAR struct mbedtls_ssl_context *http_tls_new(FAR struct http_tls_s *tls,
                                             int sd);

/****************************************************************************
 * Name: http_tls_free
 *
 * Description:
 *   Free the TLS of a connection.
 *
 ****************************************************************************/

void http_tls_free(FAR struct mbedtls_ssl_context *ssl);

/****************************************************************************
 * Name: http_tls_handshake
 *
 * Description:
 *   Do one step of the handshake.  A step with the private key takes long,
 *   so the caller can serve other clients between the steps.
 *
 * Returned Value:
 *   Zero (OK) after the last step; POLLIN or POLLOUT, the event to wait for
 *   before the next one; a negated errno value on failure.
 *
 ****************************************************************************/

int http_tls_handshake(FAR struct mbedtls_ssl_context *ssl);

/****************************************************************************
 * Name: http_tls_recv
 *
 * Description:
 *   As recv() with a non-blocking socket.
 *
 ****************************************************************************/

ssize_t http_tls_recv(FAR struct mbedtls_ssl_context *ssl, FAR void *buffer,
                      size_t len);

/****************************************************************************
 * Name: http_tls_send
 *
 * Description:
 *   As send() with a non-blocking socket.  After EAGAIN, the next call must
 *   be with the same data.
 *
 ****************************************************************************/

ssize_t http_tls_send(FAR struct mbedtls_ssl_context *ssl,
                      FAR const void *data, size_t len);

/****************************************************************************
 * Name: http_tls_pending
 *
 * Description:
 *   Check if there is data that was already received from the socket, for
 *   which poll() does not return.
 *
 ****************************************************************************/

bool http_tls_pending(FAR struct mbedtls_ssl_context *ssl);

/****************************************************************************
 * Name: http_tls_shutdown
 *
 * Description:
 *   Tell the client that there is no more data.
 *
 ****************************************************************************/

void http_tls_shutdown(FAR struct mbedtls_ssl_context *ssl);

#endif /* CONFIG_NETUTILS_HTTPSERVER_TLS */
#endif /* __APPS_NETUTILS_HTTPSERVER_HTTP_TLS_H */
