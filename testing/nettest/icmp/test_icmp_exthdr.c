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
#define EXTHDR_QUERY    130           /* Type of an MLD query */
#define EXTHDR_QUERYLEN 28            /* Size of an MLDv2 general query */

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

static int exthdr_tun(int sd, FAR char *name)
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
  strlcpy(name, ifr.ifr_name, IFNAMSIZ);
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
  char name[IFNAMSIZ];
  pthread_t thread;
  ssize_t nwritten;
  int ret = 0;
  int tun;

  memset(&rx, 0, sizeof(rx));
  rx.sd = socket(AF_INET6, SOCK_RAW, IPPROTO_ICMPV6);
  assert_true(rx.sd >= 0);
  tun = exthdr_tun(rx.sd, name);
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

#ifdef CONFIG_NET_BINDTODEVICE
/* Send an MLD query to ff02::1 and read the packet from the TUN device */

static int exthdr_query(int sd, int tun, FAR uint8_t *pkt, size_t size)
{
  uint8_t query[EXTHDR_QUERYLEN];
  struct sockaddr_in6 to;
  int retry;
  int n;

  memset(query, 0, sizeof(query));
  query[0] = EXTHDR_QUERY;
  memset(&to, 0, sizeof(to));
  to.sin6_family = AF_INET6;
  inet_pton(AF_INET6, "ff02::1", &to.sin6_addr);
  if (sendto(sd, query, sizeof(query), 0, (FAR struct sockaddr *)&to,
             sizeof(to)) != sizeof(query))
    {
      return -errno;
    }

  /* Skip what the host sends itself, like its own MLD reports */

  for (retry = 0; retry < 20; retry++)
    {
      n = read(tun, pkt, size);
      if (n > EXTHDR_QUERYLEN && pkt[n - EXTHDR_QUERYLEN] == EXTHDR_QUERY)
        {
          return n;
        }

      usleep(50 * 1000);
    }

  return -ETIMEDOUT;
}

/* The sum over the pseudo header and the ICMPv6 message: 0xffff if valid */

static uint16_t exthdr_sum(FAR const uint8_t *pkt, int len)
{
  uint32_t sum = EXTHDR_QUERYLEN + IPPROTO_ICMPV6;
  int i;

  for (i = 8; i < 40; i += 2)
    {
      sum += pkt[i] << 8 | pkt[i + 1];
    }

  for (i = len - EXTHDR_QUERYLEN; i < len; i += 2)
    {
      sum += pkt[i] << 8 | pkt[i + 1];
    }

  while (sum >> 16)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return sum;
}
#endif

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

/****************************************************************************
 * Name: test_icmp_exthdr_send
 ****************************************************************************/

#ifdef CONFIG_NET_BINDTODEVICE
void test_icmp_exthdr_send(FAR void **state)
{
  static const uint8_t alert[8] =
  {
    0, 0, 5, 2, 0, 0, 1, 0
  };

  uint8_t plain[128];
  uint8_t query[128];
  uint8_t none[128];
  uint8_t opt[8];
  char name[IFNAMSIZ];
  socklen_t optlen = sizeof(opt);
  int hops = 1;
  int badlen;
  int len[3];
  int ret[5];
  int tun;
  int sd;

  sd = socket(AF_INET6, SOCK_RAW, IPPROTO_ICMPV6);
  assert_true(sd >= 0);
  tun = exthdr_tun(sd, name);
  if (tun < 0)
    {
      close(sd);
      fail_msg("no TUN device: errno %d", errno);
    }

  ret[0] = setsockopt(sd, SOL_SOCKET, SO_BINDTODEVICE, name,
                      strlen(name) + 1);

  /* Without the options, with them, and after the header is removed */

  len[0] = exthdr_query(sd, tun, plain, sizeof(plain));
  ret[1] = setsockopt(sd, IPPROTO_IPV6, IPV6_UNICAST_HOPS, &hops,
                      sizeof(hops));
  badlen = setsockopt(sd, IPPROTO_IPV6, IPV6_HOPOPTS, alert, 7) < 0 ?
           errno : 0;
  ret[2] = setsockopt(sd, IPPROTO_IPV6, IPV6_HOPOPTS, alert, sizeof(alert));
  ret[3] = getsockopt(sd, IPPROTO_IPV6, IPV6_HOPOPTS, opt, &optlen);
  len[1] = exthdr_query(sd, tun, query, sizeof(query));
  ret[4] = setsockopt(sd, IPPROTO_IPV6, IPV6_HOPOPTS, alert, 0);
  len[2] = exthdr_query(sd, tun, none, sizeof(none));

  close(tun);
  close(sd);

  assert_int_equal(ret[0], 0);
  assert_int_equal(len[0], 40 + EXTHDR_QUERYLEN);
  assert_int_equal(plain[6], IPPROTO_ICMPV6);
  assert_int_equal(plain[7], 255);
  assert_int_equal(exthdr_sum(plain, len[0]), 0xffff);

  assert_int_equal(ret[1], 0);
  assert_int_equal(badlen, EINVAL);
  assert_int_equal(ret[2], 0);
  assert_int_equal(ret[3], 0);
  assert_int_equal(optlen, sizeof(alert));
  assert_memory_equal(opt, alert, sizeof(alert));

  assert_int_equal(len[1], EXTHDR_MLDPOS + EXTHDR_QUERYLEN);
  assert_int_equal(query[4] << 8 | query[5], 8 + EXTHDR_QUERYLEN);
  assert_int_equal(query[6], 0);                /* Hop-by-Hop Options */
  assert_int_equal(query[7], 1);                /* Hop limit */
  assert_int_equal(query[40], IPPROTO_ICMPV6);
  assert_memory_equal(&query[41], &alert[1], sizeof(alert) - 1);
  assert_int_equal(exthdr_sum(query, len[1]), 0xffff);

  assert_int_equal(ret[4], 0);
  assert_int_equal(len[2], 40 + EXTHDR_QUERYLEN);
  assert_int_equal(none[6], IPPROTO_ICMPV6);
  assert_int_equal(none[7], 1);
}
#endif
