/****************************************************************************
 * apps/testing/nettest/udp/test_udp_rebind.c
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

#include <errno.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <sys/socket.h>

#include "test_udp.h"

#ifndef CONFIG_DISABLE_PTHREAD

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_UDP_REBIND_SECS     3     /* s, how long the threads run */
#define TEST_UDP_REBIND_TICK_US  100000
#define TEST_UDP_REBIND_STALL    20    /* ticks without progress: stuck */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_udp_rebind_s
{
  int sd;                          /* The socket that is bound again */
  int ports[2];                    /* The ports that it is bound to */
  int rxport;                      /* Where the other thread sends */
  volatile bool stop;
  volatile uint32_t binds;         /* Progress of test_udp_rebind_binder() */
  volatile uint32_t sends;         /* Progress of test_udp_rebind_sender() */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_udp_rebind_binder
 *
 * Description:
 *   Bind the socket, which has a local port, again and again.  The result
 *   does not matter.
 *
 ****************************************************************************/

static FAR void *test_udp_rebind_binder(FAR void *arg)
{
  FAR struct test_udp_rebind_s *rb = arg;
  int err;
  int i = 0;

  while (!rb->stop)
    {
      test_udp_bind(rb->sd, AF_INET, rb->ports[i++ & 1], &err);
      rb->binds++;
    }

  return NULL;
}

/****************************************************************************
 * Name: test_udp_rebind_sender
 *
 * Description:
 *   Send datagrams on the socket.  Each one polls the device, and the poll
 *   locks the connection of the socket (it has a port) with the list of
 *   connections locked.
 *
 ****************************************************************************/

static FAR void *test_udp_rebind_sender(FAR void *arg)
{
  FAR struct test_udp_rebind_s *rb = arg;
  struct sockaddr_in addr;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons(rb->rxport);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  while (!rb->stop)
    {
      sendto(rb->sd, "x", 1, MSG_DONTWAIT,
             (FAR struct sockaddr *)&addr, sizeof(addr));
      rb->sends++;
    }

  return NULL;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_udp_rebind_race
 *
 * Description:
 *   One thread binds a bound UDP socket again and again while another
 *   thread sends on it.  bind() locks the connection and the list of
 *   connections, and the poll of the device does the same: if they take the
 *   two locks in different orders, both threads wait for each other
 *   forever.  The test ends after TEST_UDP_REBIND_SECS, and when the threads
 *   make no progress for TEST_UDP_REBIND_STALL ticks it reports the
 *   deadlock and ends the program, as the socket cannot be closed.
 *
 *   The test is skipped when CONFIG_RR_INTERVAL is 0: the two threads
 *   have the priority of the test and never give up the CPU without time
 *   slicing, so the test could not end.
 *
 ****************************************************************************/

void test_udp_rebind_race(FAR void **state)
{
  struct test_udp_rebind_s rb;
  pthread_t binder;
  pthread_t sender;
  uint32_t last_binds = 0;
  uint32_t last_sends = 0;
  int stalled = 0;
  int ticks;
  int err;
  int rx;
  int ret;

  if (CONFIG_RR_INTERVAL == 0)
    {
      print_message("test_udp_rebind_race: skipped, it needs time slicing "
                    "(CONFIG_RR_INTERVAL > 0)\n");
      skip();
    }

  memset(&rb, 0, sizeof(rb));
  rb.ports[0] = TEST_UDP_PORT + 61;
  rb.ports[1] = TEST_UDP_PORT + 62;
  rb.rxport   = TEST_UDP_PORT + 60;

  rx = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  ret = test_udp_bind(rx, AF_INET, rb.rxport, &err);
  assert_return_code(ret, err);

  rb.sd = test_udp_socket(state, AF_INET, SOCK_DGRAM, -1, false);
  ret = test_udp_bind(rb.sd, AF_INET, rb.ports[0], &err);
  assert_return_code(ret, err);

  ret = pthread_create(&binder, NULL, test_udp_rebind_binder, &rb);
  assert_int_equal(ret, 0);
  ret = pthread_create(&sender, NULL, test_udp_rebind_sender, &rb);
  assert_int_equal(ret, 0);

  for (ticks = 0; ticks < TEST_UDP_REBIND_SECS * 1000000 /
                          TEST_UDP_REBIND_TICK_US; ticks++)
    {
      struct sockaddr_in6 from;

      usleep(TEST_UDP_REBIND_TICK_US);

      /* Keep the receive queue of the other socket empty */

      while (test_udp_recv(rx, &from) > 0);

      if (rb.binds == last_binds || rb.sends == last_sends)
        {
          if (++stalled >= TEST_UDP_REBIND_STALL)
            {
              fprintf(stderr, "test_udp_rebind_race: deadlock: "
                      "%" PRIu32 " binds, %" PRIu32 " sends\n",
                      rb.binds, rb.sends);
              fflush(stderr);
              _exit(EXIT_FAILURE);
            }
        }
      else
        {
          stalled = 0;
        }

      last_binds = rb.binds;
      last_sends = rb.sends;
    }

  rb.stop = true;
  pthread_join(binder, NULL);
  pthread_join(sender, NULL);

  assert_true(rb.binds > 0);
  assert_true(rb.sends > 0);
}

#endif /* !CONFIG_DISABLE_PTHREAD */
