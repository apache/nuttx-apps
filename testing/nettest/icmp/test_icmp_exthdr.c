/****************************************************************************
 * apps/testing/nettest/icmp/test_icmp_exthdr.c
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

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <cmocka.h>
#include <nuttx/net/tun.h>

#include "test_icmp_exthdr.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define EXTHDR_DELAY    (200 * 1000)  /* Microseconds, to block or deliver */
#define EXTHDR_TIMEOUT  3             /* Seconds that recvmsg() waits */
#define EXTHDR_MLDPOS   48            /* IPv6 and Hop-by-Hop headers */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct exthdr_recv_s
{
  int     sd;
  int     flags;
  ssize_t len;       /* Result of recvmsg() */
  uint8_t buf[128];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

/* An MLDv2 report from fe80::99 to ff02::16 */

static const uint8_t g_report[] =
{
  /* IPv6: payload length 36, next header 0 (Hop-by-Hop), hop limit 1 */

  0x60, 0, 0, 0, 0, 36, 0, 1,
  0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x99,
  0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x16,

  /* Hop-by-Hop Options: next header ICMPv6, Router Alert, PadN */

  58, 0, 5, 2, 0, 0, 1, 0,

  /* MLDv2 report with one record: CHANGE_TO_EXCLUDE_MODE ff05::1234 */

  143, 0, 0x5d, 0x3b, 0, 0, 0, 1,
  4, 0, 0, 0,
  0xff, 0x05, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x12, 0x34
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Open a TUN device with the address fe80::1 and bring it up */

static int exthdr_tun(int sd)
{
  FAR struct sockaddr_in6 *sin6;
  struct lifreq lifr;
  struct ifreq ifr;
  int tun;

  tun = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (tun < 0)
    {
      return -1;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TUN;
  if (ioctl(tun, TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      goto errout;
    }

  memset(&lifr, 0, sizeof(lifr));
  strlcpy(lifr.lifr_name, ifr.ifr_name, IFNAMSIZ);
  sin6              = (FAR struct sockaddr_in6 *)&lifr.lifr_addr;
  sin6->sin6_family = AF_INET6;
  inet_pton(AF_INET6, "fe80::1", &sin6->sin6_addr);
  if (ioctl(sd, SIOCSLIFADDR, (unsigned long)&lifr) < 0)
    {
      goto errout;
    }

  ifr.ifr_flags = IFF_UP;
  if (ioctl(sd, SIOCSIFFLAGS, (unsigned long)&ifr) < 0)
    {
      goto errout;
    }

  return tun;

errout:
  close(tun);
  return -1;
}

static FAR void *exthdr_recv(FAR void *arg)
{
  FAR struct exthdr_recv_s *rx = arg;
  struct msghdr msg;
  struct iovec iov;

  memset(&msg, 0, sizeof(msg));
  iov.iov_base   = rx->buf;
  iov.iov_len    = sizeof(rx->buf);
  msg.msg_iov    = &iov;
  msg.msg_iovlen = 1;
  rx->len        = recvmsg(rx->sd, &msg, rx->flags);
  return NULL;
}

/* The report arrives while a thread waits in recvmsg(), or before
 * recvmsg() is called.  Both must return the MLD message only.
 */

static void exthdr_test(bool blocked)
{
  struct exthdr_recv_s rx;
  struct timeval tv;
  pthread_t thread;
  ssize_t nwritten;
  int ret = 0;
  int tun;

  memset(&rx, 0, sizeof(rx));
  rx.sd = socket(AF_INET6, SOCK_RAW, IPPROTO_ICMPV6);
  assert_true(rx.sd >= 0);
  tun = exthdr_tun(rx.sd);
  if (tun < 0)
    {
      close(rx.sd);
      fail_msg("no TUN device: errno %d", errno);
    }

  if (blocked)
    {
      tv.tv_sec  = EXTHDR_TIMEOUT;
      tv.tv_usec = 0;
      setsockopt(rx.sd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
      ret = pthread_create(&thread, NULL, exthdr_recv, &rx);
      usleep(EXTHDR_DELAY);
    }

  nwritten = write(tun, g_report, sizeof(g_report));

  if (!blocked)
    {
      usleep(EXTHDR_DELAY);
      rx.flags = MSG_DONTWAIT;
      exthdr_recv(&rx);
    }
  else if (ret == 0)
    {
      pthread_join(thread, NULL);
    }

  close(tun);
  close(rx.sd);

  assert_int_equal(ret, 0);
  assert_int_equal(nwritten, sizeof(g_report));
  assert_int_equal(rx.len, sizeof(g_report) - EXTHDR_MLDPOS);
  assert_memory_equal(rx.buf, &g_report[EXTHDR_MLDPOS], rx.len);
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_icmp_exthdr_queued
 ****************************************************************************/

void test_icmp_exthdr_queued(FAR void **state)
{
  exthdr_test(false);
}

/****************************************************************************
 * Name: test_icmp_exthdr_blocked
 ****************************************************************************/

void test_icmp_exthdr_blocked(FAR void **state)
{
  exthdr_test(true);
}
