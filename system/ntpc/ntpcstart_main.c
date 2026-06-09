/****************************************************************************
 * apps/system/ntpc/ntpcstart_main.c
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

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <nuttx/config.h>

#include <stdlib.h>
#include <stdio.h>

#include "netutils/ntpclient.h"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: ntpc_usage
 ****************************************************************************/

static void ntpc_usage(FAR const char *progname)
{
  fprintf(stderr, "Usage: %s [<server>[;<server>...]]\n", progname);
  fprintf(stderr,
          "  Start the NTP daemon.\n"
          "  Without arguments, servers are taken from DHCP or the\n"
          "  build-time configuration.\n"
          "  With an argument, a ';'-separated list of NTP server\n"
          "  hostnames or IP addresses can be specified, e.g.:\n"
          "    %s \"pool.ntp.org;time.google.com\"\n",
          progname);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * ntpcstart_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  int pid;

  if (argc > 2)
    {
      ntpc_usage(argv[0]);
      return EXIT_FAILURE;
    }

  printf("Starting NTP client...\n");

  if (argc == 2)
    {
      /* A specific NTP server (list) was provided on the command line. */

      printf("Using NTP servers: %s\n", argv[1]);
      pid = ntpc_start_with_list(argv[1]);
    }
  else
    {
      /* Use the default servers from DHCP or the build-time config. */

      printf("Using NTP servers: %s\n", CONFIG_NETUTILS_NTPCLIENT_SERVER);
      pid = ntpc_start();
    }

  if (pid < 0)
    {
      fprintf(stderr, "ERROR: ntpc_start() failed\n");
      return EXIT_FAILURE;
    }

  printf("NTP client started successfully (task ID: %d)\n", pid);
  printf("NTP client is now running in the background\n");

  return EXIT_SUCCESS;
}
