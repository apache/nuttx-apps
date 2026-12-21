/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_mroute.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip_mroute.h>
#include <sys/socket.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IGMPRAW_V2LEAVE     0x17
#define IGMPRAW_ALLROUTERS  "224.0.0.2"
#define IGMPRAW_V3ROUTERS   "224.0.0.22"

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int igmpraw_mrt(int sd, int option)
{
  int one = 1;

  return setsockopt(sd, IPPROTO_IP, option, &one, sizeof(one)) < 0 ?
         -errno : 0;
}

/* Inject an IGMP message of another host for a group and return how many
 * packets the socket got.
 */

static int igmpraw_mroute_send(FAR struct igmpraw_s *fx, int sd,
                               FAR const char *dst, uint8_t type,
                               FAR const char *group)
{
  uint8_t pkt[IGMPRAW_PKTSIZE];

  test_igmpraw_inject_wait(fx, pkt,
                           test_igmpraw_igmp(pkt, dst, type, 0, group,
                                             false));
  return test_igmpraw_count(sd, NULL);
}

/* Count the IGMPv2 reports of the stack for the joined group and for every
 * other group.
 */

static void igmpraw_mroute_reports(FAR struct igmpraw_s *fx,
                                   FAR int *joined, FAR int *others)
{
  uint8_t buf[IGMPRAW_PKTSIZE];
  struct pollfd pfd;
  uint8_t group[4];
  int hl;

  *joined = 0;
  *others = 0;
  inet_pton(AF_INET, IGMPRAW_GROUP, group);
  pfd.fd     = fx->tun;
  pfd.events = POLLIN;

  /* The TUN device holds one packet: read until the answer time is over */

  while (poll(&pfd, 1, IGMPRAW_ANSWER_WAIT / 1000) > 0 &&
         read(fx->tun, buf, sizeof(buf)) > 0)
    {
      hl = (buf[0] & 0x0f) * 4;
      if (buf[9] == IGMPRAW_PROTO_IGMP && buf[hl] == IGMPRAW_V2REPORT)
        {
          if (memcmp(&buf[hl + 4], group, 4) == 0)
            {
              (*joined)++;
            }
          else
            {
              (*others)++;
            }
        }
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_mroute_owner
 *
 * Description:
 *   The IGMP messages of another host to groups that were not joined are
 *   received while there is a multicast routing owner, and only then.
 *
 ****************************************************************************/

void test_igmpraw_mroute_owner(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct sockaddr_storage ss;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  uint8_t buf[IGMPRAW_PKTSIZE];
  socklen_t fromlen;
  int other;
  int len;
  int sd;

  sd    = test_igmpraw_open(fx, IPPROTO_IGMP);
  other = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0 && other >= 0);

  /* No owner: nothing */

  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_OTHER,
                                       IGMPRAW_V2REPORT, IGMPRAW_OTHER), 0);
  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_ALLROUTERS,
                                       IGMPRAW_V2LEAVE, IGMPRAW_OTHER), 0);

  /* Owner: a v2 report, the whole packet and its source address */

  assert_int_equal(igmpraw_mrt(sd, MRT_INIT), 0);

  len = test_igmpraw_igmp(pkt, IGMPRAW_OTHER, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_OTHER, false);
  test_igmpraw_inject_wait(fx, pkt, len);

  memset(&ss, 0xff, sizeof(ss));
  fromlen = sizeof(ss);
  assert_int_equal(test_igmpraw_recv(sd, buf, sizeof(buf), &ss, &fromlen,
                                     NULL), len);
  assert_memory_equal(buf, pkt, len);
  test_igmpraw_check_addr(&ss, fromlen);

  /* One copy for each socket, the owner or not */

  assert_int_equal(test_igmpraw_count(sd, NULL), 0);
  assert_int_equal(test_igmpraw_count(other, NULL), 1);

  /* A v2 leave and a message to the IGMPv3 routers */

  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_ALLROUTERS,
                                       IGMPRAW_V2LEAVE, IGMPRAW_OTHER), 1);
  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_V3ROUTERS,
                                       0x22, NULL), 1);

  /* A joined group: still one copy */

  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_GROUP,
                                       IGMPRAW_V2REPORT, IGMPRAW_GROUP), 1);

  /* No owner again: nothing */

  assert_int_equal(igmpraw_mrt(sd, MRT_DONE), 0);
  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_OTHER,
                                       IGMPRAW_V2REPORT, IGMPRAW_OTHER), 0);
}

/****************************************************************************
 * Name: test_igmpraw_mroute_filter
 *
 * Description:
 *   With an owner, a UDP packet to a group that was not joined and an IGMP
 *   packet with a bad IP header checksum are not received.
 *
 ****************************************************************************/

void test_igmpraw_mroute_filter(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int len;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);
  assert_int_equal(igmpraw_mrt(sd, MRT_INIT), 0);

  test_igmpraw_inject_wait(fx, pkt, test_igmpraw_udp(pkt, IGMPRAW_OTHER));
  assert_int_equal(test_igmpraw_count(sd, NULL), 0);

#ifdef CONFIG_NET_IPV4_CHECKSUMS
  len = test_igmpraw_igmp(pkt, IGMPRAW_OTHER, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_OTHER, false);
  pkt[10] ^= 0x55;
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 0);
#endif

  /* The same report with a good checksum is received */

  len = test_igmpraw_igmp(pkt, IGMPRAW_OTHER, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_OTHER, false);
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 1);
}

/****************************************************************************
 * Name: test_igmpraw_mroute_host
 *
 * Description:
 *   The IGMP protocol of the host does not see the report that the owner
 *   gets: the host does not become a member of the group, so it answers a
 *   general query only for the group that it joined.
 *
 ****************************************************************************/

void test_igmpraw_mroute_host(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int joined;
  int others;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);
  assert_int_equal(igmpraw_mrt(sd, MRT_INIT), 0);

  test_igmpraw_settle(fx);
  assert_int_equal(igmpraw_mroute_send(fx, sd, IGMPRAW_OTHER,
                                       IGMPRAW_V2REPORT, IGMPRAW_OTHER), 1);

  test_igmpraw_inject(fx, pkt,
                      test_igmpraw_igmp(pkt, IGMPRAW_ALLSYSTEMS,
                                        IGMPRAW_QUERY, 10, NULL, false));
  igmpraw_mroute_reports(fx, &joined, &others);
  assert_int_equal(joined, 1);
  assert_int_equal(others, 0);
}
