/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_recv.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <nuttx/net/icmp.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_create
 *
 * Description:
 *   SOCK_RAW with IPPROTO_IGMP can be created and has no packet queued,
 *   SOCK_DGRAM with IPPROTO_IGMP fails.
 *
 ****************************************************************************/

void test_igmpraw_create(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t buf;
  int ret;
  int sd;

  /* SOCK_RAW, IPPROTO_IGMP: created */

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  /* Empty queue, MSG_DONTWAIT: EAGAIN */

  assert_int_equal(test_igmpraw_recv(sd, &buf, 1, NULL, NULL, NULL),
                   -EAGAIN);

  /* SOCK_DGRAM, IPPROTO_IGMP: EPROTONOSUPPORT */

  sd = socket(AF_INET, SOCK_DGRAM, IPPROTO_IGMP);
  ret = sd < 0 ? -errno : 0;
  if (sd >= 0)
    {
      close(sd);
    }

  assert_int_equal(ret, -EPROTONOSUPPORT);
}

/****************************************************************************
 * Name: test_igmpraw_unsupported
 *
 * Description:
 *   A raw IGMP socket cannot send, and has no ICMP_FILTER.
 *
 ****************************************************************************/

void test_igmpraw_unsupported(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct sockaddr_in to;
  uint32_t filter = 0;
  socklen_t len = sizeof(filter);
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int ret;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  memset(pkt, 0, sizeof(pkt));
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  inet_pton(AF_INET, IGMPRAW_GROUP, &to.sin_addr);

  /* sendto(): EOPNOTSUPP */

  ret = sendto(sd, pkt, IGMPRAW_LEN, 0, (FAR struct sockaddr *)&to,
               sizeof(to));
  assert_int_equal(ret < 0 ? -errno : ret, -EOPNOTSUPP);

  /* setsockopt(ICMP_FILTER): EOPNOTSUPP */

  ret = setsockopt(sd, SOL_RAW, ICMP_FILTER, &filter, sizeof(filter));
  assert_int_equal(ret < 0 ? -errno : ret, -EOPNOTSUPP);

  /* getsockopt(ICMP_FILTER): EOPNOTSUPP */

  ret = getsockopt(sd, SOL_RAW, ICMP_FILTER, &filter, &len);
  assert_int_equal(ret < 0 ? -errno : ret, -EOPNOTSUPP);
}

/****************************************************************************
 * Name: test_igmpraw_receive
 *
 * Description:
 *   A report to the joined group is received with the whole packet and the
 *   source address; so are a general query and a packet with a bad IGMP
 *   checksum.
 *
 ****************************************************************************/

void test_igmpraw_receive(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct sockaddr_storage ss;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  uint8_t buf[IGMPRAW_PKTSIZE];
  socklen_t fromlen;
  int msgflags;
  int len;
  int ret;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  len = test_igmpraw_igmp(pkt, IGMPRAW_GROUP, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_GROUP, false);
  test_igmpraw_inject_wait(fx, pkt, len);

  memset(&ss, 0xff, sizeof(ss));
  fromlen = sizeof(ss);
  msgflags = -1;
  ret = test_igmpraw_recv(sd, buf, sizeof(buf), &ss, &fromlen, &msgflags);

  /* Report to the joined group: length with the IP header */

  assert_int_equal(ret, len);

  /* The data is the packet, IP header and option included */

  assert_memory_equal(buf, pkt, len);

  /* msg_flags is 0 */

  assert_int_equal(msgflags, 0);

  /* The address: its length, AF_INET, the source, port 0, zeroed */

  test_igmpraw_check_addr(&ss, fromlen);

  /* A general query to 224.0.0.1 is received */

  len = test_igmpraw_igmp(pkt, IGMPRAW_ALLSYSTEMS, IGMPRAW_QUERY, 10, NULL,
                          false);
  test_igmpraw_inject_wait(fx, pkt, len);
  ret = test_igmpraw_recv(sd, buf, sizeof(buf), NULL, NULL, NULL);
  assert_true(ret == len && buf[IGMPRAW_IPHDRLEN] == IGMPRAW_QUERY);

  /* NuttX answers the query within 1 s with a report for the group */

  usleep(IGMPRAW_ANSWER_WAIT);
  test_igmpraw_drain(fx);

  /* A bad IGMP checksum: still received */

  len = test_igmpraw_igmp(pkt, IGMPRAW_GROUP, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_GROUP, true);
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 1);
}

/****************************************************************************
 * Name: test_igmpraw_filter
 *
 * Description:
 *   A report to a group that was not joined, a UDP packet to the joined
 *   group and an ICMP echo request are not received.
 *
 ****************************************************************************/

void test_igmpraw_filter(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int len;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  /* A report to a group not joined: not received */

  len = test_igmpraw_igmp(pkt, IGMPRAW_OTHER, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_OTHER, false);
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 0);

  /* UDP to the joined group: not received */

  len = test_igmpraw_udp(pkt, IGMPRAW_GROUP);
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 0);

  /* ICMP echo request: not received */

  len = test_igmpraw_echo(pkt);
  test_igmpraw_inject_wait(fx, pkt, len);
  assert_int_equal(test_igmpraw_count(sd, NULL), 0);
}

/****************************************************************************
 * Name: test_igmpraw_truncate
 *
 * Description:
 *   A short buffer truncates the packet, sets MSG_TRUNC and consumes it.
 *
 ****************************************************************************/

void test_igmpraw_truncate(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  uint8_t buf[10];
  int msgflags = 0;
  int ret;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  test_igmpraw_inject_wait(fx, pkt,
                           test_igmpraw_igmp(pkt, IGMPRAW_GROUP,
                                             IGMPRAW_V2REPORT, 0,
                                             IGMPRAW_GROUP, false));
  ret = test_igmpraw_recv(sd, buf, sizeof(buf), NULL, NULL, &msgflags);

  /* 10 byte buffer: truncated */

  assert_int_equal(ret, sizeof(buf));

  /* 10 byte buffer: MSG_TRUNC */

  assert_int_equal(msgflags & MSG_TRUNC, MSG_TRUNC);

  /* The truncated packet is consumed */

  assert_int_equal(test_igmpraw_count(sd, NULL), 0);
}
