/****************************************************************************
 * apps/testing/nettest/http/test_http.h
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

#ifndef __APPS_TESTING_NETTEST_HTTP_TEST_HTTP_H
#define __APPS_TESTING_NETTEST_HTTP_TEST_HTTP_H

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* The tests of TLS also need the client, and create their certificate */

#if defined(CONFIG_NETUTILS_HTTPSERVER_TLS) && \
    defined(CONFIG_MBEDTLS_SSL_CLI_C) && \
    defined(CONFIG_MBEDTLS_X509_CRT_WRITE_C)
#  define TEST_TLS
#endif

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

void test_webclient_request(FAR void **state);
void test_webclient_response(FAR void **state);
void test_webclient_redirect(FAR void **state);
void test_webclient_flags(FAR void **state);
void test_webclient_longline(FAR void **state);
void test_webclient_sink_error(FAR void **state);
void test_webclient_host(FAR void **state);
void test_webclient_proxy(FAR void **state);

void test_server_requests(FAR void **state);
void test_server_keepalive(FAR void **state);
void test_server_longline(FAR void **state);
void test_server_clients(FAR void **state);
void test_server_burst(FAR void **state);
void test_server_large(FAR void **state);
void test_server_header(FAR void **state);
void test_server_timeout(FAR void **state);

void test_server_files(FAR void **state);
void test_server_file_changes(FAR void **state);

void test_multipart_forms(FAR void **state);
void test_multipart_buffer(FAR void **state);

void test_server_ws_open(FAR void **state);
void test_server_ws_frames(FAR void **state);
void test_server_ws_ready(FAR void **state);
void test_server_ws_large(FAR void **state);
void test_server_ws_ping(FAR void **state);

void test_server_tls_open(FAR void **state);
void test_server_tls_requests(FAR void **state);
void test_server_tls_session(FAR void **state);
void test_server_tls_clients(FAR void **state);

#endif /* __APPS_TESTING_NETTEST_HTTP_TEST_HTTP_H */
