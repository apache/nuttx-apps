/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_multi.c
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
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* A receiver that waits for longer than this has failed */

#define IGMPRAW_RCVTIMEO_S  3

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct igmpraw_waiter_s
{
  int                     sd;        /* Raw socket to receive on */
  int                     ret;       /* Result of recvfrom() */
  uint8_t                 type;      /* Type of the IGMP or ICMP packet */
  struct sockaddr_storage from;      /* Source address */
  socklen_t               fromlen;   /* Its length */
  pthread_t               thread;
  bool                    started;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *igmpraw_waiter(FAR void *arg)
{
  FAR struct igmpraw_waiter_s *w = arg;
  uint8_t buf[IGMPRAW_PKTSIZE];

  memset(&w->from, 0xff, sizeof(w->from));
  w->fromlen = sizeof(w->from);
  w->ret = recvfrom(w->sd, buf, sizeof(buf), 0,
                    (FAR struct sockaddr *)&w->from, &w->fromlen);
  if (w->ret < 0)
    {
      w->ret = -errno;
    }
  else
    {
      w->type = buf[(buf[0] & 0x0f) * 4];
    }

  return NULL;
}

/* Start a receiver that blocks in recvfrom() on a raw socket */

static void igmpraw_wait_start(FAR struct igmpraw_waiter_s *w, int sd)
{
  struct timeval tv;

  tv.tv_sec  = IGMPRAW_RCVTIMEO_S;
  tv.tv_usec = 0;
  setsockopt(sd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

  memset(w, 0, sizeof(*w));
  w->sd      = sd;
  w->started = pthread_create(&w->thread, NULL, igmpraw_waiter, w) == 0;
}

/* Wait for a receiver, a thread that was started must not outlive the
 * case that owns its data.
 */

static void igmpraw_wait_join(FAR struct igmpraw_waiter_s *w)
{
  if (w->started)
    {
      pthread_join(w->thread, NULL);
    }
}

/* Two receivers blocked in recvfrom() on two raw sockets of the same
 * protocol both get the whole packet, and the stack still processes it.
 */

static void igmpraw_two_blocked(FAR struct igmpraw_s *fx, int proto)
{
  struct igmpraw_waiter_s w[2];
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int sd[2];
  int len;
  int i;

  for (i = 0; i < 2; i++)
    {
      sd[i] = test_igmpraw_open(fx, proto);
      assert_true(sd[i] >= 0);
    }

  for (i = 0; i < 2; i++)
    {
      igmpraw_wait_start(&w[i], sd[i]);
    }

  usleep(IGMPRAW_INPUT_WAIT);
  test_igmpraw_drain(fx);

  if (proto == IPPROTO_IGMP)
    {
      len = test_igmpraw_igmp(pkt, IGMPRAW_ALLSYSTEMS, IGMPRAW_QUERY, 10,
                              NULL, false);
    }
  else
    {
      len = test_igmpraw_echo(pkt);
    }

  test_igmpraw_inject(fx, pkt, len);
  for (i = 0; i < 2; i++)
    {
      igmpraw_wait_join(&w[i]);
    }

  /* Both receivers get the whole packet */

  assert_true(w[0].started && w[1].started);
  assert_int_equal(w[0].ret, len);
  assert_int_equal(w[1].ret, len);

  if (proto == IPPROTO_ICMP)
    {
      /* The address of a blocked raw ICMP receiver */

      test_igmpraw_check_addr(&w[0].from, w[0].fromlen);

      /* The host still answers the echo request */

      usleep(IGMPRAW_INPUT_WAIT);
      assert_true(test_igmpraw_replies(fx) > 0);
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_two
 *
 * Description:
 *   Two IGMP sockets each get a copy; a raw ICMP socket gets no IGMP, but
 *   still gets ICMP, and a raw IGMP socket gets no ICMP.
 *
 ****************************************************************************/

void test_igmpraw_two(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int nigmp;
  int sd;
  int sd2;
  int sdi;

  sd  = test_igmpraw_open(fx, IPPROTO_IGMP);
  sd2 = test_igmpraw_open(fx, IPPROTO_IGMP);
  sdi = test_igmpraw_open(fx, IPPROTO_ICMP);
  assert_true(sd >= 0 && sd2 >= 0 && sdi >= 0);

  test_igmpraw_inject_wait(fx, pkt,
                           test_igmpraw_igmp(pkt, IGMPRAW_GROUP,
                                             IGMPRAW_V2REPORT, 0,
                                             IGMPRAW_GROUP, false));

  /* Two IGMP sockets: the first gets a copy, and the second */

  assert_int_equal(test_igmpraw_count(sd, NULL), 1);
  assert_int_equal(test_igmpraw_count(sd2, NULL), 1);

  /* A raw ICMP socket: no IGMP */

  test_igmpraw_count(sdi, &nigmp);
  assert_int_equal(nigmp, 0);

  /* A raw ICMP socket: still gets ICMP */

  test_igmpraw_inject_wait(fx, pkt, test_igmpraw_echo(pkt));
  assert_true(test_igmpraw_count(sdi, NULL) > 0);

  /* A raw IGMP socket: no ICMP */

  assert_int_equal(test_igmpraw_count(sd2, NULL), 0);
}

/****************************************************************************
 * Name: test_igmpraw_blocked
 *
 * Description:
 *   A receiver blocked in recvfrom() gets the query, and IGMP still
 *   answers it.
 *
 ****************************************************************************/

void test_igmpraw_blocked(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct igmpraw_waiter_s w;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  /* The report that NuttX repeats after the join must not be taken for
   * the answer to the query.
   */

  test_igmpraw_settle(fx);

  igmpraw_wait_start(&w, sd);
  usleep(IGMPRAW_INPUT_WAIT);
  test_igmpraw_drain(fx);

  /* Maximum response time 1 s: NuttX reports the group within it */

  test_igmpraw_inject(fx, pkt,
                      test_igmpraw_igmp(pkt, IGMPRAW_ALLSYSTEMS,
                                        IGMPRAW_QUERY, 10, NULL, false));
  igmpraw_wait_join(&w);

  /* Blocked recv(): gets the query, and its IGMP type */

  assert_true(w.started);
  assert_int_equal(w.ret, IGMPRAW_IGMPLEN);
  assert_int_equal(w.type, IGMPRAW_QUERY);

  /* IGMP still answers the query */

  usleep(IGMPRAW_ANSWER_WAIT);
  assert_true(test_igmpraw_reports(fx) > 0);
}

/****************************************************************************
 * Name: test_igmpraw_blocked_igmp / test_igmpraw_blocked_icmp
 *
 * Description:
 *   Two receivers blocked at the same time on two raw sockets of one
 *   protocol both get the whole packet.
 *
 ****************************************************************************/

void test_igmpraw_blocked_igmp(FAR void **state)
{
  igmpraw_two_blocked(*state, IPPROTO_IGMP);
}

void test_igmpraw_blocked_icmp(FAR void **state)
{
  igmpraw_two_blocked(*state, IPPROTO_ICMP);
}

/****************************************************************************
 * Name: test_igmpraw_icmp_addr
 *
 * Description:
 *   A queued packet on a raw ICMP socket returns the whole source address
 *   and its length.
 *
 ****************************************************************************/

void test_igmpraw_icmp_addr(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct sockaddr_storage ss;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  uint8_t buf[IGMPRAW_PKTSIZE];
  socklen_t fromlen;
  int ret;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_ICMP);
  assert_true(sd >= 0);

  test_igmpraw_inject_wait(fx, pkt, test_igmpraw_echo(pkt));
  memset(&ss, 0xff, sizeof(ss));
  fromlen = sizeof(ss);
  ret = test_igmpraw_recv(sd, buf, sizeof(buf), &ss, &fromlen, NULL);

  /* Raw ICMP, queued: received */

  assert_int_equal(ret, 32);

  /* Its address */

  test_igmpraw_check_addr(&ss, fromlen);
}
