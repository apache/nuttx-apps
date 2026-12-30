/****************************************************************************
 * apps/testing/net/webclient/host/include/nuttx/debug.h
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

#ifndef __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_DEBUG_H
#define __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_DEBUG_H

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stdio.h>
#include <stdlib.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* With HOST_LOG the texts are made, but not shown, so that a sanitizer sees
 * all of their arguments.
 */

#ifdef HOST_LOG
#  define nerr(...)  host_log(__VA_ARGS__)
#  define nwarn(...) host_log(__VA_ARGS__)
#  define ninfo(...) host_log(__VA_ARGS__)
#else
#  define nerr(...)
#  define nwarn(...)
#  define ninfo(...)
#endif

#ifdef CONFIG_DEBUG_ASSERTIONS
#  define DEBUGASSERT(f) \
     do \
       { \
         if (!(f)) \
           { \
             fprintf(stderr, "%s:%d: ASSERTION: %s\n", __FILE__, __LINE__, \
                     #f); \
             abort(); \
           } \
       } \
     while (0)
#else
#  define DEBUGASSERT(f)
#endif

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

#ifdef HOST_LOG
void host_log(const char *format, ...)
  __attribute__((format(printf, 1, 2)));
#endif

#endif /* __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_DEBUG_H */
