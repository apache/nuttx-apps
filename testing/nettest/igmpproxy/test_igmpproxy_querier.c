/****************************************************************************
 * apps/testing/nettest/igmpproxy/test_igmpproxy_querier.c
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

/* The general queries: two at the start, then one for each interval */

void test_igmpproxy_query(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  struct proxy_pkt_s q[3];
  uint8_t addr[4];
  int i;

  proxy_daemon(fx, "-i4", "-r2");
  usleep(5500 * 1000);

  for (i = 0; i < 3; i++)
    {
      assert_true(proxy_get(fx, PROXY_D1, PROXY_QUERY, NULL, i, &q[i]));
    }

  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 3);
  assert_int_equal(proxy_count(fx, PROXY_D2, PROXY_QUERY, NULL), 3);
  assert_int_equal(proxy_count(fx, PROXY_UP, PROXY_QUERY, NULL), 0);
  assert_in_range(q[1].ms - q[0].ms, 900, 1200);
  assert_in_range(q[2].ms - q[1].ms, 3900, 4200);

  /* Router Alert, TTL 1, our address, to 224.0.0.1; 2 s, the checksum */

  assert_int_equal(q[0].data[0], 0x46);
  assert_int_equal(q[0].data[8], 1);
  assert_int_equal(q[0].data[20], 0x94);
  inet_pton(AF_INET, "10.1.1.5", addr);
  assert_memory_equal(&q[0].data[12], addr, 4);
  inet_pton(AF_INET, PROXY_ALLHOSTS, addr);
  assert_memory_equal(&q[0].data[16], addr, 4);
  assert_int_equal(q[0].data[3], 32);
  assert_int_equal(q[0].data[24 + 1], 20);
  assert_int_equal(proxy_chksum(&q[0].data[24], 8), 0);
}

/* The router with the lowest address sends the queries */

void test_igmpproxy_election(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  struct proxy_pkt_s q;
  uint8_t addr[4];

  proxy_daemon(fx, "-i2", "-r1");
  usleep(1000 * 1000);

  /* A higher address changes nothing */

  proxy_v2(fx, PROXY_D1, "10.1.1.200", PROXY_QUERY, NULL);
  proxy_clear(fx);
  usleep(2200 * 1000);
  assert_true(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL) >= 1);

  /* A lower one silences us on its network, for 2 * 2 s + 0.5 s.  This
   * router must ask for the group then: a leave alone does nothing.
   */

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D1, "10.1.1.2", PROXY_QUERY, NULL);
  proxy_clear(fx);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, PROXY_G1);
  usleep(2300 * 1000);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 0);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 0);
  assert_true(proxy_count(fx, PROXY_D2, PROXY_QUERY, NULL) >= 1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);

  /* Its query for the group ends the membership after 2 s */

  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D1, "10.1.1.2", PROXY_QUERY, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
  usleep(2000 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 0);

  /* It is gone: we are the querier again */

  usleep(2600 * 1000);
  assert_true(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL) >= 1);

  /* With a new address that is lower we take over at the next interval */

  proxy_v2(fx, PROXY_D1, "10.1.1.2", PROXY_QUERY, NULL);
  assert_int_equal(proxy_setaddr(fx, PROXY_D1, -1, "10.1.1.1"), 0);
  proxy_clear(fx);
  usleep(2300 * 1000);
  assert_true(proxy_get(fx, PROXY_D1, PROXY_QUERY, NULL, 0, &q));
  inet_pton(AF_INET, "10.1.1.1", addr);
  assert_memory_equal(&q.data[12], addr, 4);
}

/* -n: no queries at all */

void test_igmpproxy_noquerier(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  uint8_t pkt[PROXY_PKTLEN];
  uint8_t msg[16];

  proxy_daemon(fx, "-n", NULL);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2LEAVE, PROXY_G1);
  usleep(2200 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);

  /* v3 queries with the S flag, or for a source, change nothing */

  memset(msg, 0, sizeof(msg));
  msg[0] = PROXY_QUERY;
  msg[1] = 10;
  inet_pton(AF_INET, PROXY_G1, &msg[4]);
  msg[8] = 0x08;
  proxy_inject(fx, PROXY_D1, pkt,
               proxy_igmp(pkt, "10.1.1.200", PROXY_G1, msg, 12));
  msg[8]  = 0;
  msg[11] = 1;
  proxy_inject(fx, PROXY_D1, pkt,
               proxy_igmp(pkt, "10.1.1.200", PROXY_G1, msg, 16));
  usleep(2200 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);

  /* One for the group does.  The other router may have any address. */

  msg[11] = 0;
  proxy_inject(fx, PROXY_D1, pkt,
               proxy_igmp(pkt, "10.1.1.200", PROXY_G1, msg, 12));
  usleep(2200 * 1000);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 0);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 0);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, PROXY_G1), 0);
}

/* No query is sent from 0.0.0.0.  The queries start when there is an
 * address.
 */

void test_igmpproxy_noaddr(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;

  assert_int_equal(proxy_setaddr(fx, PROXY_D1, -1, NULL), 0);
  proxy_daemon(fx, "-i2", "-r1");
  usleep(2300 * 1000);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 0);
  assert_true(proxy_count(fx, PROXY_D2, PROXY_QUERY, NULL) >= 2);

  assert_int_equal(proxy_setaddr(fx, PROXY_D1, -1, "10.1.1.5"), 0);
  proxy_v2(fx, PROXY_D1, PROXY_HOST1, PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);
  usleep(2200 * 1000);
  assert_true(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL) >= 1);
}

/* Several addresses: hosts of each subnet are found, and the queries have
 * the first address, or are not sent if it is not set.
 */

#ifdef CONFIG_NETDEV_MULTIPLE_IPv4
void test_igmpproxy_addrs(FAR void **state)
{
  FAR struct proxy_test_s *fx = *state;
  struct proxy_pkt_s q;
  uint8_t addr[4];

  assert_int_equal(proxy_setaddr(fx, PROXY_D1, 0, "10.1.7.1"), 0);
  proxy_daemon(fx, "-i2", "-r1");
  proxy_v2(fx, PROXY_D1, "10.1.7.99", PROXY_V2REPORT, PROXY_G1);
  assert_int_equal(proxy_forwarded(fx, PROXY_G1), 1);

  assert_true(proxy_get(fx, PROXY_D1, PROXY_QUERY, NULL, 0, &q));
  inet_pton(AF_INET, "10.1.1.5", addr);
  assert_memory_equal(&q.data[12], addr, 4);

  /* A query from our second address is not another router */

  proxy_v2(fx, PROXY_D1, "10.1.7.1", PROXY_QUERY, NULL);
  assert_int_equal(proxy_setaddr(fx, PROXY_D1, -1, NULL), 0);
  usleep(2200 * 1000);
  proxy_clear(fx);
  usleep(2200 * 1000);
  assert_int_equal(proxy_count(fx, PROXY_D1, PROXY_QUERY, NULL), 0);

  proxy_v2(fx, PROXY_D1, "10.1.7.99", PROXY_V2REPORT, PROXY_G2);
  assert_int_equal(proxy_forwarded(fx, PROXY_G2), 1);
}
#endif
