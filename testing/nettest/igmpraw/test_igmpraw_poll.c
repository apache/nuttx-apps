/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_poll.c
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

#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IGMPRAW_POLL_DELAY    (300 * 1000)  /* Microseconds */
#define IGMPRAW_POLL_TIMEOUT  2000          /* Milliseconds */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct igmpraw_late_s
{
  FAR struct igmpraw_s *fx;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int len;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Thread: wait until the case waits in poll(), then inject the packet */

static FAR void *igmpraw_late(FAR void *arg)
{
  FAR struct igmpraw_late_s *late = arg;

  usleep(IGMPRAW_POLL_DELAY);
  test_igmpraw_inject(late->fx, late->pkt, late->len);
  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_poll
 *
 * Description:
 *   A raw IGMP socket cannot send, so it never has a device.  It waits in
 *   poll() and a report arrives during the wait: poll() must return POLLIN
 *   at once, not at the timeout.
 *
 ****************************************************************************/

void test_igmpraw_poll(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct igmpraw_late_s late;
  struct timespec start;
  struct timespec end;
  struct pollfd pfd;
  uint8_t buf[IGMPRAW_PKTSIZE];
  pthread_t thread;
  long elapsed;
  int ret;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  late.fx  = fx;
  late.len = test_igmpraw_igmp(late.pkt, IGMPRAW_GROUP, IGMPRAW_V2REPORT,
                               0, IGMPRAW_GROUP, false);
  ret = pthread_create(&thread, NULL, igmpraw_late, &late);
  assert_int_equal(ret, 0);

  pfd.fd      = sd;
  pfd.events  = POLLIN;
  pfd.revents = 0;
  clock_gettime(CLOCK_MONOTONIC, &start);
  ret = poll(&pfd, 1, IGMPRAW_POLL_TIMEOUT);
  clock_gettime(CLOCK_MONOTONIC, &end);
  pthread_join(thread, NULL);

  elapsed = (end.tv_sec - start.tv_sec) * 1000 +
            (end.tv_nsec - start.tv_nsec) / 1000000;
  printf("  poll() returned %d revents 0x%x after %ld ms\n", ret,
         pfd.revents, elapsed);
  assert_int_equal(ret, 1);
  assert_true((pfd.revents & POLLIN) != 0);
  assert_true(elapsed < IGMPRAW_POLL_TIMEOUT);
  assert_int_equal(test_igmpraw_recv(sd, buf, sizeof(buf), NULL, NULL,
                                     NULL), late.len);
}
