/****************************************************************************
 * apps/testing/nettest/icmp/test_icmp.c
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
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>

#include "test_icmp_exthdr.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_ICMP_DELAY    (300 * 1000)  /* Microseconds before the send */
#define TEST_ICMP_TIMEOUT  2000          /* Milliseconds that poll() waits */
#define TEST_ICMP_SETTLE   (200 * 1000)  /* Time for loopback delivery */
#define TEST_ICMP_LEN      16            /* Echo request: header + payload */
#define TEST_ICMP_ID       0x4e54

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct test_icmp_sender_s
{
  int family;  /* AF_INET or AF_INET6 */
  int sd;      /* Raw socket that sends the echo request */
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_icmp_chksum
 ****************************************************************************/

static uint16_t test_icmp_chksum(FAR const uint8_t *buf, size_t len)
{
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i + 1 < len; i += 2)
    {
      sum += (buf[i] << 8) | buf[i + 1];
    }

  if (i < len)
    {
      sum += buf[i] << 8;
    }

  while (sum >> 16)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return ~sum & 0xffff;
}

/****************************************************************************
 * Name: test_icmp_send
 *
 * Description:
 *   Send an echo request from the raw socket sd to dst.  For ICMPv6 the
 *   stack fills in the checksum.  Return the result of sendto().
 *
 ****************************************************************************/

static ssize_t test_icmp_send(int family, int sd, FAR const char *dst)
{
  struct sockaddr_storage to;
  uint8_t pkt[TEST_ICMP_LEN];
  socklen_t addrlen;
  uint16_t sum;

  memset(pkt, 0, sizeof(pkt));
  memset(&to, 0, sizeof(to));
  pkt[0] = family == AF_INET ? 8 : 128;  /* Echo request */
  pkt[4] = TEST_ICMP_ID >> 8;
  pkt[5] = TEST_ICMP_ID & 0xff;
  memcpy(&pkt[8], "nettest", 7);

  if (family == AF_INET)
    {
      FAR struct sockaddr_in *sin = (FAR struct sockaddr_in *)&to;

      sum    = test_icmp_chksum(pkt, sizeof(pkt));
      pkt[2] = sum >> 8;
      pkt[3] = sum & 0xff;
      sin->sin_family = AF_INET;
      inet_pton(AF_INET, dst, &sin->sin_addr);
      addrlen = sizeof(struct sockaddr_in);
    }
  else
    {
      FAR struct sockaddr_in6 *sin6 = (FAR struct sockaddr_in6 *)&to;

      sin6->sin6_family = AF_INET6;
      inet_pton(AF_INET6, dst, &sin6->sin6_addr);
      addrlen = sizeof(struct sockaddr_in6);
    }

  return sendto(sd, pkt, sizeof(pkt), 0, (FAR struct sockaddr *)&to,
                addrlen);
}

/****************************************************************************
 * Name: test_icmp_socket
 ****************************************************************************/

static int test_icmp_socket(int family)
{
  int sd;

  sd = socket(family, SOCK_RAW,
              family == AF_INET ? IPPROTO_ICMP : IPPROTO_ICMPV6);
  assert_true(sd >= 0);
  return sd;
}

/****************************************************************************
 * Name: test_icmp_loopback
 ****************************************************************************/

static FAR const char *test_icmp_loopback(int family)
{
  return family == AF_INET ? "127.0.0.1" : "::1";
}

/****************************************************************************
 * Name: test_icmp_sender
 *
 * Description:
 *   Thread: wait until the other thread waits in poll(), then send an
 *   echo request to the loopback address.
 *
 ****************************************************************************/

static FAR void *test_icmp_sender(FAR void *arg)
{
  FAR struct test_icmp_sender_s *sender = arg;

  usleep(TEST_ICMP_DELAY);
  test_icmp_send(sender->family, sender->sd,
                 test_icmp_loopback(sender->family));
  return NULL;
}

/****************************************************************************
 * Name: test_icmp_poll
 *
 * Description:
 *   A raw socket that has never sent anything waits in poll() and a packet
 *   arrives for it during the wait: poll() must return POLLIN at once,
 *   not at the timeout.
 *
 ****************************************************************************/

static void test_icmp_poll(int family)
{
  struct test_icmp_sender_s sender;
  struct timespec start;
  struct timespec end;
  struct pollfd pfd;
  uint8_t buf[128];
  pthread_t thread;
  long elapsed;
  ssize_t len;
  int rd;
  int ret;

  rd            = test_icmp_socket(family);
  sender.family = family;
  sender.sd     = test_icmp_socket(family);

  ret = pthread_create(&thread, NULL, test_icmp_sender, &sender);
  assert_int_equal(ret, 0);

  pfd.fd      = rd;
  pfd.events  = POLLIN;
  pfd.revents = 0;
  clock_gettime(CLOCK_MONOTONIC, &start);
  ret = poll(&pfd, 1, TEST_ICMP_TIMEOUT);
  clock_gettime(CLOCK_MONOTONIC, &end);
  pthread_join(thread, NULL);

  elapsed = (end.tv_sec - start.tv_sec) * 1000 +
            (end.tv_nsec - start.tv_nsec) / 1000000;
  len     = recv(rd, buf, sizeof(buf), MSG_DONTWAIT);

  close(sender.sd);
  close(rd);

  print_message("poll() returned %d revents 0x%x after %ld ms, "
                "recv() %zd\n", ret, pfd.revents, elapsed, len);
  assert_int_equal(ret, 1);
  assert_true((pfd.revents & POLLIN) != 0);
  assert_true(elapsed < TEST_ICMP_TIMEOUT);
  assert_true(len > 0);
}

/****************************************************************************
 * Name: test_icmp_senderr
 *
 * Description:
 *   A packet is queued on a raw socket, then a send on that socket fails
 *   (no route to the address).  The queued packet must still be there.
 *
 ****************************************************************************/

static void test_icmp_senderr(int family, FAR const char *unreachable)
{
  uint8_t buf[128];
  ssize_t ret;
  ssize_t len;
  int err;
  int sd;
  int rd;

  rd = test_icmp_socket(family);
  sd = test_icmp_socket(family);

  ret = test_icmp_send(family, sd, test_icmp_loopback(family));
  assert_int_equal(ret, TEST_ICMP_LEN);
  usleep(TEST_ICMP_SETTLE);

  ret = test_icmp_send(family, rd, unreachable);
  err = ret < 0 ? errno : 0;
  len = recv(rd, buf, sizeof(buf), MSG_DONTWAIT);

  close(sd);
  close(rd);

  if (ret >= 0)
    {
      skip();  /* A device routes the address: no send error to test */
    }

  print_message("sendto() errno %d, then recv() %zd\n", err, len);
  assert_true(len > 0);
}

#ifdef CONFIG_NET_ICMP_SOCKET
/****************************************************************************
 * Name: test_icmp_poll_ipv4
 ****************************************************************************/

static void test_icmp_poll_ipv4(FAR void **state)
{
  test_icmp_poll(AF_INET);
}

/****************************************************************************
 * Name: test_icmp_senderr_ipv4
 ****************************************************************************/

static void test_icmp_senderr_ipv4(FAR void **state)
{
  test_icmp_senderr(AF_INET, "192.0.2.1");
}
#endif

#ifdef CONFIG_NET_ICMPv6_SOCKET
/****************************************************************************
 * Name: test_icmp_poll_ipv6
 ****************************************************************************/

static void test_icmp_poll_ipv6(FAR void **state)
{
  test_icmp_poll(AF_INET6);
}

/****************************************************************************
 * Name: test_icmp_senderr_ipv6
 ****************************************************************************/

static void test_icmp_senderr_ipv6(FAR void **state)
{
  test_icmp_senderr(AF_INET6, "2001:db8::1");
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: main
 ****************************************************************************/

int main(int argc, FAR char *argv[])
{
  const struct CMUnitTest icmp_tests[] =
    {
#ifdef CONFIG_NET_ICMP_SOCKET
      cmocka_unit_test(test_icmp_poll_ipv4),
      cmocka_unit_test(test_icmp_senderr_ipv4),
#endif
#ifdef CONFIG_NET_ICMPv6_SOCKET
      cmocka_unit_test(test_icmp_poll_ipv6),
      cmocka_unit_test(test_icmp_senderr_ipv6),
#if defined(CONFIG_NET_TUN) && defined(CONFIG_NET_SOCKOPTS)
      cmocka_unit_test(test_icmp_exthdr_queued),
      cmocka_unit_test(test_icmp_exthdr_blocked),
#ifdef CONFIG_NET_BINDTODEVICE
      cmocka_unit_test(test_icmp_exthdr_send),
#endif
#endif
#endif
    };

  int ret;

  /* The optional argument is a cmocka filter, to run some of the cases */

  if (argc > 1)
    {
      cmocka_set_test_filter(argv[1]);
    }

  ret = cmocka_run_group_tests(icmp_tests, NULL, NULL);

  /* In a flat build the next cmocka program uses the same filter: clear
   * it, so that it does not point to argv[1] after the exit.
   */

  if (argc > 1)
    {
      cmocka_set_test_filter(NULL);
    }

  return ret;
}
