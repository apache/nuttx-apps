/****************************************************************************
 * apps/testing/net/webclient/host/include/nuttx/config.h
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

#ifndef __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_CONFIG_H
#define __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_CONFIG_H

/* What the library needs of the configuration of NuttX, for a build on the
 * host.  A Makefile or script can set the numbers.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

/* In NuttX each header of the C library gives this */

#include <nuttx/compiler.h>

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#ifndef CONFIG_WEBCLIENT_MAXHTTPLINE
#  define CONFIG_WEBCLIENT_MAXHTTPLINE 200
#endif

#ifndef CONFIG_WEBCLIENT_MAXHOSTNAME
#  define CONFIG_WEBCLIENT_MAXHOSTNAME 40
#endif

#ifndef CONFIG_WEBCLIENT_MAXFILENAME
#  define CONFIG_WEBCLIENT_MAXFILENAME 100
#endif

#ifndef CONFIG_WEBCLIENT_MAXHEADERS
#  define CONFIG_WEBCLIENT_MAXHEADERS 65536
#endif

#ifndef CONFIG_WEBCLIENT_MAXREDIRECT
#  define CONFIG_WEBCLIENT_MAXREDIRECT 50
#endif

/* HOST_NO_xxx is for an option that is on by default */

#ifndef HOST_NO_PROXY
#  define CONFIG_WEBCLIENT_PROXY 1
#endif

#ifndef HOST_NO_TLS
#  define CONFIG_WEBCLIENT_TLS 1
#endif

#ifndef HOST_NO_NONBLOCKING
#  define CONFIG_WEBCLIENT_NONBLOCKING 1
#endif

#ifndef HOST_NO_UPLOAD
#  define CONFIG_WEBCLIENT_UPLOAD 1
#endif

#ifndef HOST_NO_ASSERTIONS
#  define CONFIG_DEBUG_ASSERTIONS 1
#endif

#ifndef HOST_NOT_FULL
#  define CONFIG_TESTING_WEBCLIENT_FULL 1
#endif

#define CONFIG_WEBCLIENT_MAXMIMESIZE 32
#define CONFIG_WEBCLIENT_TIMEOUT 10
#define CONFIG_NSH_WGET_USERAGENT "NuttX/6.xx.x (; http://www.nuttx.org/)"
#define CONFIG_LIBC_NETDB 1
#define CONFIG_NETUTILS_CODECS 1
#define CONFIG_CODECS_URLCODE 1
#define CONFIG_NET_IPv4 1

#endif /* __APPS_TESTING_NET_WEBCLIENT_HOST_INCLUDE_NUTTX_CONFIG_H */
