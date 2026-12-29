/****************************************************************************
 * apps/examples/httpserver/httpserver.h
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

#ifndef __APPS_EXAMPLES_HTTPSERVER_HTTPSERVER_H
#define __APPS_EXAMPLES_HTTPSERVER_HTTPSERVER_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <signal.h>
#include <stddef.h>

#include "netutils/http_server.h"

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

/* The handlers of the resources, each one with its option in Kconfig */

int tasks_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp);
int io_handler(FAR struct http_request_s *req, enum http_event_e event,
               FAR struct http_response_s *resp);
int network_handler(FAR struct http_request_s *req, enum http_event_e event,
                    FAR struct http_response_s *resp);
int scan_handler(FAR struct http_request_s *req, enum http_event_e event,
                 FAR struct http_response_s *resp);
int files_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp);
int file_handler(FAR struct http_request_s *req, enum http_event_e event,
                 FAR struct http_response_s *resp);
int shell_handler(FAR struct http_request_s *req, enum http_event_e event,
                  FAR struct http_response_s *resp);

/****************************************************************************
 * Name: io_initialize
 *
 * Description:
 *   Open the LED and the button.  A board can have only one of them.
 *
 * Input Parameters:
 *   waitmask - The signal mask for the time that the server waits.  The
 *              signal of the button is only accepted there: in the middle
 *              of a send() it would close the connection.
 *
 ****************************************************************************/

void io_initialize(FAR sigset_t *waitmask);

/****************************************************************************
 * Name: tls_initialize
 *
 * Description:
 *   Load the certificate and the private key.
 *
 * Returned Value:
 *   NULL on failure, after a message.
 *
 ****************************************************************************/

FAR const struct http_tls_config_s *tls_initialize(void);

/****************************************************************************
 * Name: tls_free
 *
 * Description:
 *   Free the certificate and the private key, after the close.
 *
 ****************************************************************************/

void tls_free(void);

/****************************************************************************
 * Name: json_string
 *
 * Description:
 *   Write a string from outside, such as the name of a network, as a JSON
 *   string with its quotes.  Control characters become a '?'.
 *
 * Returned Value:
 *   The length, which is no more than 2 * strlen(str) + 2.  There must be
 *   place for that.
 *
 ****************************************************************************/

size_t json_string(FAR char *buffer, FAR const char *str);

#endif /* __APPS_EXAMPLES_HTTPSERVER_HTTPSERVER_H */
