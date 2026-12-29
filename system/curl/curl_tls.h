/****************************************************************************
 * apps/system/curl/curl_tls.h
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

#ifndef __APPS_SYSTEM_CURL_CURL_TLS_H
#define __APPS_SYSTEM_CURL_CURL_TLS_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stdbool.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "netutils/webclient.h"

/****************************************************************************
 * Public Types
 ****************************************************************************/

struct curl_tls_s
{
  mbedtls_entropy_context  entropy;
  mbedtls_ctr_drbg_context drbg;
  mbedtls_x509_crt         ca;
  mbedtls_ssl_config       conf;
  bool                     silent; /* Do not print what a transfer does */
};

/****************************************************************************
 * Public Data
 ****************************************************************************/

extern const struct webclient_tls_ops g_curl_tls_ops;

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int curl_tls_init(FAR struct curl_tls_s *tls, FAR const char *cafile);
void curl_tls_free(FAR struct curl_tls_s *tls);

#endif /* __APPS_SYSTEM_CURL_CURL_TLS_H */
