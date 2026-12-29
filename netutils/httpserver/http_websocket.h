/****************************************************************************
 * apps/netutils/httpserver/http_websocket.h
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

#ifndef __APPS_NETUTILS_HTTPSERVER_HTTP_WEBSOCKET_H
#define __APPS_NETUTILS_HTTPSERVER_HTTP_WEBSOCKET_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/compiler.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The lengths of the values of Sec-WebSocket-Key and Sec-WebSocket-Accept */

#define HTTP_WS_KEYLEN    24
#define HTTP_WS_ACCEPTLEN 28

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/****************************************************************************
 * Name: http_ws_accept
 *
 * Description:
 *   Get the answer to the key of a client, as RFC 6455 section 4.2.2 says.
 *
 * Input Parameters:
 *   key    - The key, of HTTP_WS_KEYLEN characters
 *   accept - The location to return the answer, as a string
 *
 ****************************************************************************/

void http_ws_accept(FAR const char *key, FAR char *accept);

#endif /* __APPS_NETUTILS_HTTPSERVER_HTTP_WEBSOCKET_H */
