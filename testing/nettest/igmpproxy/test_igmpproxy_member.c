/****************************************************************************
 * apps/testing/nettest/igmpproxy/test_igmpproxy_member.c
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

#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <sys/wait.h>

#include "test_igmpproxy.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/* Wrong arguments: the daemon ends with an error */

void test_igmpproxy_options(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  FAR char *up = fx->ifname[PROXY_UP];
  FAR char *d1 = fx->ifname[PROXY_D1];
  FAR char *prog = CONFIG_NETUTILS_IGMPPROXY_PROGNAME;
  FAR char *nodown[] =
    {
      prog, "-u", up, NULL
    };

  FAR char *noup[] =
    {
      prog, "-d", d1, NULL
    };

  FAR char *twice[] =
    {
      prog, "-u", up, "-d", up, NULL
    };

  FAR char *unknown[] =
    {
      prog, "-u", up, "-d", "nodev9", NULL
    };

  FAR char *times[] =
    {
      prog, "-u", up, "-d", d1, "-i", "5", "-r", "5", NULL
    };

  FAR char *good[] =
    {
      prog, "-u", up, "-d", d1, NULL
    };

  assert_int_equal(proxy_run(nodown), 1);
  assert_int_equal(proxy_run(noup), 1);
  assert_int_equal(proxy_run(twice), 1);
  assert_int_equal(proxy_run(unknown), 1);
  assert_int_equal(proxy_run(times), 1);

  /* A second daemon: the routing has an owner */

  proxy_daemon(fx, NULL, NULL);
  assert_int_equal(proxy_run(good), 1);
  assert_int_equal(proxy_daemon_stop(fx, SIGTERM), 0);

  /* Two devices in one subnet */

  assert_int_equal(proxy_setaddr(fx, PROXY_D1, -1, "10.1.0.6"), 0);
  assert_int_equal(proxy_run(good), 1);
}

/* v1 and v2 reports: only the downstreams with members get the group, and
 * the router is a member on the upstream while there are any.
 */

void test_igmpproxy_v2(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;

  proxy_daemon(fx, NULL, NULL);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G2), 0);
  assert_true(proxy_count(fx, PROXY_UP, PROXY_V2REPORT, PROXY_G1) > 0);
  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2REPORT, PROXY_G2), 0);

  proxy_v2(fx, PROXY_D2, PROXY_HOST2, PROXY_V1REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 3);

  proxy_v2(fx, PROXY_D2, PROXY_HOST2, PROXY_V2REPORT, PROXY_G2);
  assert_int_equal(proxy_forwarded(fx, PROXY_G2), 2);
  assert_true(proxy_count(fx, PROXY_UP, PROXY_V2REPORT, PROXY_G2) > 0);

  /* The router sends no report to the hosts */

  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_V2REPORT, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_D2, PROXY_V2REPORT, PROXY_G1), 0);
}

/* A leave: two queries for the group, 1 s apart.  Without a report the group
 * stops after 2 s, on this downstream only.
 */

void test_igmpproxy_leave(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  struct proxy_pkt_s q[2];

  proxy_daemon(fx, NULL, NULL);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D2, PROXY_HOST2, PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 3);

  /* Another host still wants the group */

  proxy_clear(fx);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, PROXY_G1);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 1);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1B, PROXY_V2REPORT, PROXY_G1);
  usleep(2500 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 3);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 1);

  /* No other host: a second leave does not start the check again */

  proxy_clear(fx);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1B, PROXY_V2LEAVE, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 3);
  usleep(700 * 1000);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, PROXY_G1);
  usleep(1200 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 2);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 2);
  assert_int_equal(proxy_count(fx, PROXY_D2, PROXY_QUERY, PROXY_G1), 0);

  /* To the group, answer within 1 s */

  assert_true(proxy_get(fx, PROXY_D1, PROXY_QUERY, PROXY_G1, 0, &q[0]));
  assert_true(proxy_get(fx, PROXY_D1, PROXY_QUERY, PROXY_G1, 1, &q[1]));
  assert_in_range(q[1].ms - q[0].ms, 900, 1200);
  assert_memory_equal(&q[0].data[16], &q[0].data[24 + 4], 4);
  assert_int_equal(q[0].data[24 + 1], 10);

  /* The last member: the router leaves the group on the upstream */

  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2LEAVE, PROXY_G1), 0);
  proxy_v2(fx, PROXY_D2, PROXY_HOST2, PROXY_V2LEAVE, PROXY_G1);
  usleep(2200 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2LEAVE, PROXY_G1), 1);
}

/* -f: the group stops at the leave, without a query */

void test_igmpproxy_fastleave(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;

  proxy_daemon(fx, "-f", NULL);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2LEAVE, PROXY_G1), 1);
}

/* No report any more: the group stops after 2 * 2 s + 1 s */

void test_igmpproxy_expire(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;

  proxy_daemon(fx, "-i2", "-r1");
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  usleep(3000 * 1000);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  usleep(4000 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
  usleep(1000 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
}

/* The records of v3 reports */

static void proxy_v3_record(FAR struct proxy_test_s *fx, int record,
                            int nsrcs, int forwarded)
{
  proxy_v3(fx, PROXY_D1, PROXY_HOST1, record, PROXY_G1, nsrcs);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), forwarded);
  proxy_v3(fx, PROXY_D1, PROXY_HOST1, PROXY_TO_IN, PROXY_G1, 0);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
}

void test_igmpproxy_v3(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t msg[24];

  proxy_daemon(fx, "-f", NULL);
  proxy_v3_record(fx, PROXY_IS_EX, 0, 1);
  proxy_v3_record(fx, PROXY_TO_EX, 0, 1);
  proxy_v3_record(fx, PROXY_TO_EX, 1, 1);
  proxy_v3_record(fx, PROXY_IS_IN, 2, 1);
  proxy_v3_record(fx, PROXY_TO_IN, 1, 1);
  proxy_v3_record(fx, PROXY_ALLOW, 1, 1);
  proxy_v3_record(fx, PROXY_TO_IN, 0, 0);
  proxy_v3_record(fx, PROXY_IS_IN, 0, 0);
  proxy_v3_record(fx, PROXY_BLOCK, 1, 0);

  /* BLOCK does not end a membership */

  proxy_v3(fx, PROXY_D1, PROXY_HOST1, PROXY_TO_EX, PROXY_G1, 0);
  proxy_v3(fx, PROXY_D1, PROXY_HOST1, PROXY_BLOCK, PROXY_G1, 1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
  proxy_v3(fx, PROXY_D1, PROXY_HOST1, PROXY_TO_IN, PROXY_G1, 0);

  /* The second record is not complete: the first one is not used either.
   * Then more records than there are.
   */

  memset(msg, 0, sizeof(msg));
  msg[0]  = PROXY_V3REPORT;
  msg[7]  = 2;
  msg[8]  = PROXY_TO_EX;
  inet_pton(AF_INET, PROXY_G1, &msg[12]);
  msg[16] = PROXY_TO_EX;
  msg[18] = 0xff;
  msg[19] = 0xff;
  inet_pton(AF_INET, PROXY_G2, &msg[20]);
  proxy_inject(fx, PROXY_D1, pkt,
               proxy_igmp(pkt, PROXY_HOST1, PROXY_V3ROUTERS, msg, 24));
  usleep(PROXY_WAIT);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
  assert_int_equal(proxy_forwarded(fx, PROXY_G2), 0);

  msg[6] = 0xff;
  proxy_inject(fx, PROXY_D1, pkt,
               proxy_igmp(pkt, PROXY_HOST1, PROXY_V3ROUTERS, msg, 16));
  usleep(PROXY_WAIT);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
}

/* Reports that are not used */

void test_igmpproxy_ignored(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t msg[8] =
    {
      PROXY_V2REPORT, 0, 0, 0, 239, 1, 1, 1
    };

  int len;

  proxy_daemon(fx, NULL, NULL);

  /* The source: none, not on a downstream, on the upstream, our own */

  proxy_v2(fx, PROXY_D1, "0.0.0.0", PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D1, "10.9.9.9", PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_UP, PROXY_SENDER, PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D1, "10.1.1.5", PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);

  /* A bad IGMP checksum */

  len = proxy_igmp(pkt, PROXY_HOST1, PROXY_G1, msg, sizeof(msg));
  pkt[len - 6] ^= 0x55;
  proxy_inject(fx, PROXY_D1, pkt, len);
  usleep(PROXY_WAIT);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);

  /* A group of 224.0.0.0/24 and one that is not multicast */

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, "224.0.0.251");
  proxy_v3(fx, PROXY_D1, PROXY_HOST1, PROXY_TO_EX, "10.1.1.7", 0);
  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2REPORT,
                               "224.0.0.251"), 0);

  /* The daemon still works */

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
}

/* More groups than the table holds */

void test_igmpproxy_full(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  char group[16];
  int max = CONFIG_NETUTILS_IGMPPROXY_MAXGROUPS;
  int i;

  if (max > CONFIG_NET_IPFORWARD_MULTICAST_NENTRIES)
    {
      max = CONFIG_NET_IPFORWARD_MULTICAST_NENTRIES;
    }

  proxy_daemon(fx, "-f", NULL);
  for (i = 0; i <= max; i++)
    {
      snprintf(group, sizeof(group), "239.2.%d.1", i);
      proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, group);
      assert_int_equal(proxy_forwarded(fx, group), i < max);
      proxy_clear(fx);
    }

  /* Room again: the next report of the group is enough */

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, "239.2.0.1");
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, group);
  assert_int_equal(proxy_forwarded(fx, group), 1);
  assert_int_equal(proxy_forwarded(fx, "239.2.0.1"), 0);
  assert_int_equal(proxy_forwarded(fx, "239.2.1.1"), 1);
}

/* Nothing is forwarded after the daemon ends, and a new one can start */

void test_igmpproxy_exit(FAR void **state)
{
  static const int signals[] =
    {
      SIGTERM, SIGINT
    };

  FAR struct proxy_test_s *fx = *state;
  int i;

  for (i = 0; i < 2; i++)
    {
      proxy_daemon(fx, NULL, NULL);
      assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
      proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
      assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
      assert_int_equal(proxy_daemon_stop(fx, signals[i]), 0);
      assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
      assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_V2LEAVE, PROXY_G1),
                       1);
    }
}
