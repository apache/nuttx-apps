/****************************************************************************
 * apps/testing/net/webclient/host/int16.c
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

/* The functions for a URL with an int of 16 bits, as some targets of NuttX
 * have it.  The headers of the system need the real one, so they come first.
 */

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>
#include <nuttx/compiler.h>

#include <sys/types.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define int short
#include "webclient_url.c"
#undef int

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static const unsigned int ports[] =
  {
    1, 80, 32767, 32768, 40000, 65535, 65536, 98304, 0
  };

  struct wget_server_s server;
  FAR const char *path;
  char url[40];
  bool other;
  int failed = 0;
  int ret;
  int i;

  for (i = 0; i < sizeof(ports) / sizeof(ports[0]); i++)
    {
      bool bad = ports[i] == 0 || ports[i] > 65535;

      memset(&server, 0, sizeof(server));
      snprintf(url, sizeof(url), "http://a.test:%u/x", ports[i]);
      ret = webclient_parse_url(url, &server, &path, &other);
      if (bad ? ret != -EINVAL : ret != 0 || server.port != ports[i])
        {
          printf("%s: returned %d, port %u\n", url, ret, server.port);
          failed++;
        }
    }

  printf("16-bit int: %d ports, %d wrong\n", i, failed);
  return failed == 0 ? 0 : 1;
}
