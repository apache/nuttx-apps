/****************************************************************************
 * apps/testing/libc/inetnetof/inetnetof_main.c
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

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct netof_case_s
{
  FAR const char *addr;       /* The address */
  in_addr_t net;              /* The expected inet_netof() */
  in_addr_t host;             /* The expected inet_lnaof() */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Split the address into the network and host parts, and join the parts
 * again with inet_makeaddr().  Return the number of errors: 0 or 1.
 */

static int check(FAR const struct netof_case_s *tc)
{
  struct in_addr in;
  struct in_addr out;
  in_addr_t net;
  in_addr_t host;

  in.s_addr = inet_addr(tc->addr);
  net  = inet_netof(in);
  host = inet_lnaof(in);
  out  = inet_makeaddr(net, host);

  if (net != tc->net || host != tc->host || out.s_addr != in.s_addr)
    {
      printf("FAIL: %s: net 0x%08x host 0x%08x makeaddr 0x%08x, "
             "expected 0x%08x 0x%08x 0x%08x\n", tc->addr,
             (unsigned int)net, (unsigned int)host,
             (unsigned int)ntohl(out.s_addr), (unsigned int)tc->net,
             (unsigned int)tc->host, (unsigned int)ntohl(in.s_addr));
      return 1;
    }

  printf("PASS: %s: net 0x%x host 0x%x\n", tc->addr,
         (unsigned int)net, (unsigned int)host);
  return 0;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  static const struct netof_case_s cases[] =
  {
    /* Class A */

    {
      "0.0.0.0", 0x00, 0x000000
    },
    {
      "10.1.2.3", 0x0a, 0x010203
    },
    {
      "127.0.0.1", 0x7f, 0x000001
    },

    /* Class B */

    {
      "128.0.0.0", 0x8000, 0x0000
    },
    {
      "172.16.5.4", 0xac10, 0x0504
    },
    {
      "191.255.255.255", 0xbfff, 0xffff
    },

    /* Class C */

    {
      "192.0.2.1", 0xc00002, 0x01
    },
    {
      "192.168.1.20", 0xc0a801, 0x14
    },
    {
      "223.255.255.255", 0xdfffff, 0xff
    },

    /* Class D and E are split like class C */

    {
      "224.0.0.1", 0xe00000, 0x01
    },
    {
      "240.1.2.3", 0xf00102, 0x03
    },
  };

  struct in_addr in;
  int nerrors = 0;
  size_t i;

  for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
      nerrors += check(&cases[i]);
    }

  /* A network number of 2^24 or more is used as it is */

  in = inet_makeaddr(0x7f000000, 0x01);
  if (in.s_addr != inet_addr("127.0.0.1"))
    {
      printf("FAIL: inet_makeaddr(0x7f000000, 1): 0x%08x\n",
             (unsigned int)ntohl(in.s_addr));
      nerrors++;
    }
  else
    {
      printf("PASS: inet_makeaddr(0x7f000000, 1)\n");
    }

  printf("inetnetof: %d errors\n", nerrors);
  return nerrors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
