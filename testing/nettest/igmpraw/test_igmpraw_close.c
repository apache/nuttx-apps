/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_close.c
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

#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <cmocka.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

/* Packets injected while sockets are opened and closed */

#define IGMPRAW_CLOSE_PACKETS   200
#define IGMPRAW_CLOSE_LOOPS     50

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct igmpraw_flood_s
{
  FAR struct igmpraw_s *fx;
  volatile bool         stop;    /* Set to stop the thread */
  int                   sent;    /* Packets injected */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static FAR void *igmpraw_flood(FAR void *arg)
{
  FAR struct igmpraw_flood_s *flood = arg;
  uint8_t pkt[IGMPRAW_PKTSIZE];
  int len;

  len = test_igmpraw_igmp(pkt, IGMPRAW_GROUP, IGMPRAW_V2REPORT, 0,
                          IGMPRAW_GROUP, false);
  while (!flood->stop && flood->sent < IGMPRAW_CLOSE_PACKETS)
    {
      test_igmpraw_inject(flood->fx, pkt, len);
      flood->sent++;
      usleep(2000);
    }

  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_close
 *
 * Description:
 *   Open and close sockets while reports are injected, some with packets
 *   still queued, then check that no I/O buffer is lost and that a new
 *   socket still receives.
 *
 ****************************************************************************/

void test_igmpraw_close(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  struct igmpraw_flood_s flood;
  uint8_t buf[IGMPRAW_PKTSIZE];
  pthread_t thread;
  bool started;
  int before;
  int after;
  int ok = 0;
  int sd;
  int i;

  /* The first flood leaves one more I/O buffer in use in the stack, with
   * or without raw sockets.  Run it once before taking the baseline.
   */

  memset(&flood, 0, sizeof(flood));
  flood.fx   = fx;
  flood.sent = IGMPRAW_CLOSE_PACKETS - 20;
  igmpraw_flood(&flood);
  before = test_igmpraw_iobfree(fx);

  memset(&flood, 0, sizeof(flood));
  flood.fx = fx;
  started = pthread_create(&thread, NULL, igmpraw_flood, &flood) == 0;

  for (i = 0; i < IGMPRAW_CLOSE_LOOPS; i++)
    {
      sd = socket(AF_INET, SOCK_RAW, IPPROTO_IGMP);
      if (sd < 0)
        {
          continue;
        }

      ok++;
      usleep(1000 * (i % 7));
      if ((i & 1) != 0)
        {
          test_igmpraw_recv(sd, buf, sizeof(buf), NULL, NULL, NULL);
        }

      close(sd);
    }

  flood.stop = true;
  if (started)
    {
      pthread_join(thread, NULL);
    }

  after = test_igmpraw_iobfree(fx);
  printf("  %d opened, %d injected, free I/O buffers %d -> %d\n",
         ok, flood.sent, before, after);

  /* Open and close while packets arrive */

  assert_true(started);
  assert_int_equal(ok, IGMPRAW_CLOSE_LOOPS);

  /* No I/O buffer lost */

  assert_true(before < 0 || before == after);

  /* A new socket still receives */

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);
  test_igmpraw_inject_wait(fx, buf,
                           test_igmpraw_igmp(buf, IGMPRAW_GROUP,
                                             IGMPRAW_V2REPORT, 0,
                                             IGMPRAW_GROUP, false));
  assert_int_equal(test_igmpraw_count(sd, NULL), 1);
}
