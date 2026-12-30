/****************************************************************************
 * apps/testing/net/webclient/host/host.c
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

/* What the test program (../webclient_test.c) needs on a host.  The Makefile
 * uses host_getaddrinfo() in place of getaddrinfo().
 */

#undef getaddrinfo

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>
#include <nuttx/debug.h>

#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/****************************************************************************
 * Public Function Prototypes
 ****************************************************************************/

int host_getaddrinfo(FAR const char *name, FAR const char *service,
                     FAR const struct addrinfo *hint,
                     FAR struct addrinfo **info);

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: host_getaddrinfo
 *
 * Description:
 *   The only known name is 127.0.0.1, so that a test never asks a name
 *   server or opens a connection to another computer.
 *
 ****************************************************************************/

int host_getaddrinfo(FAR const char *name, FAR const char *service,
                     FAR const struct addrinfo *hint,
                     FAR struct addrinfo **info)
{
  if (name == NULL || strcmp(name, "127.0.0.1") != 0)
    {
      return EAI_NONAME;
    }

  return getaddrinfo(name, service, hint, info);
}

/****************************************************************************
 * Name: host_log
 ****************************************************************************/

void host_log(FAR const char *format, ...)
{
  char text[512];
  va_list ap;

  va_start(ap, format);
  vsnprintf(text, sizeof(text), format, ap);
  va_end(ap);
}
