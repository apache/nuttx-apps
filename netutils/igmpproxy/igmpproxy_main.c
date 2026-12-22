/****************************************************************************
 * apps/netutils/igmpproxy/igmpproxy_main.c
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

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "igmpproxy.h"

/****************************************************************************
 * Private Data
 ****************************************************************************/

static volatile sig_atomic_t g_stop;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static void proxy_signal(int signo)
{
  g_stop = 1;
}

static void proxy_usage(void)
{
  fprintf(stderr,
          "Usage: igmpproxy -u <upstream> -d <downstream> [-d ...]\n"
          "                 [-i <interval>] [-r <response>] [-f] [-n]\n"
          "  -u  Device that the multicast traffic comes from\n"
          "  -d  Device with receivers, up to %d\n"
          "  -i  Query interval in seconds (125)\n"
          "  -r  Maximum response time in seconds (10, at most 25)\n"
          "  -f  Stop at a leave, do not ask for other members\n"
          "  -n  Send no queries, another router does\n", PROXY_MAXDOWN);
}

static int proxy_addvif(FAR struct proxy_s *p, int vif, FAR const char *name)
{
  int i;

  if (vif >= PROXY_NVIFS)
    {
      fprintf(stderr, "igmpproxy: too many downstreams\n");
      return -1;
    }

  for (i = 0; i < PROXY_NVIFS; i++)
    {
      if (strcmp(p->vif[i].name, name) == 0)
        {
          fprintf(stderr, "igmpproxy: %s is given twice\n", name);
          return -1;
        }
    }

  p->vif[vif].ifindex = if_nametoindex(name);
  if (p->vif[vif].ifindex == 0)
    {
      fprintf(stderr, "igmpproxy: no device %s\n", name);
      return -1;
    }

  strlcpy(p->vif[vif].name, name, sizeof(p->vif[vif].name));
  return 0;
}

static int proxy_options(FAR struct proxy_s *p, int argc, FAR char *argv[])
{
  int interval = 125;
  int maxresp = 10;
  int opt;

  p->nvifs = 1;
  while ((opt = getopt(argc, argv, "u:d:i:r:fn")) != -1)
    {
      switch (opt)
        {
          case 'u':
            if (p->vif[PROXY_UPSTREAM].ifindex != 0)
              {
                fprintf(stderr, "igmpproxy: more than one upstream\n");
                return -1;
              }

            if (proxy_addvif(p, PROXY_UPSTREAM, optarg) < 0)
              {
                return -1;
              }
            break;

          case 'd':
            if (proxy_addvif(p, p->nvifs, optarg) < 0)
              {
                return -1;
              }

            p->nvifs++;
            break;

          case 'i':
            interval = atoi(optarg);
            break;

          case 'r':
            maxresp = atoi(optarg);
            break;

          case 'f':
            p->fastleave = true;
            break;

          case 'n':
            p->noquerier = true;
            break;

          default:
            proxy_usage();
            return -1;
        }
    }

  /* The answers to a query must arrive before the next one */

  if (optind != argc || p->nvifs < 2 ||
      p->vif[PROXY_UPSTREAM].ifindex == 0 || maxresp < 1 || maxresp > 25 ||
      interval <= maxresp || interval > 3600)
    {
      proxy_usage();
      return -1;
    }

  p->interval = interval * 1000;
  p->maxresp  = maxresp * 1000;
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: igmpproxy_main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  FAR struct proxy_s *p;
  struct sigaction act;
  struct pollfd pfd;
  int ret;

  p = zalloc(sizeof(*p));
  if (p == NULL)
    {
      fprintf(stderr, "igmpproxy: out of memory\n");
      return EXIT_FAILURE;
    }

  if (proxy_options(p, argc, argv) < 0)
    {
      free(p);
      return EXIT_FAILURE;
    }

  g_stop = 0;
  memset(&act, 0, sizeof(act));
  act.sa_handler = proxy_signal;
  sigaction(SIGTERM, &act, NULL);
  sigaction(SIGINT, &act, NULL);

  pfd.fd     = proxy_ipv4_open(p);
  pfd.events = POLLIN;
  if (pfd.fd < 0)
    {
      fprintf(stderr, "igmpproxy: cannot start: %d\n", pfd.fd);
      free(p);
      return EXIT_FAILURE;
    }

  proxy_start(p);
  while (!g_stop)
    {
      ret = poll(&pfd, 1, proxy_timers(p));
      if (ret > 0)
        {
          proxy_ipv4_input(p);
        }
      else if (ret < 0 && errno != EINTR)
        {
          perror("igmpproxy: poll");
          break;
        }
    }

  proxy_stop(p);
  proxy_ipv4_close(p);
  ret = g_stop ? EXIT_SUCCESS : EXIT_FAILURE;
  free(p);
  return ret;
}
