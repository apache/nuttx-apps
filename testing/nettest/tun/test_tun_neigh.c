/****************************************************************************
 * apps/testing/nettest/tun/test_tun_neigh.c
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
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/arp.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <nuttx/net/tun.h>

#include "test_tun.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define NEIGH_NET4       0x0a4f0000  /* 10.79.0.0/24: .1 is the TAP device */
#define NEIGH_PORT       5079
#define NEIGH_WAIT_MS    5000        /* For a frame that must come */
#define NEIGH_IDLE_MS    500         /* No more frames come */
#define NEIGH_COUNT      (2 * CONFIG_IOB_NBUFFERS)
#define NEIGH_LONG       1000

#define ETH_LEN          14
#define ARP_LEN          28
#define IP4_LEN          20
#define IP6_LEN          40
#define UDP_LEN          8
#define NA_LEN           32          /* Neighbor Advertisement, one option */

/* The frames that the peer sees */

#define NEIGH_NONE       0
#define NEIGH_REQUEST    1           /* It asks for the address of the peer */
#define NEIGH_DATA       2           /* A datagram for the peer */

/* The address resolution needs this time before it gives up, so that the
 * cases with several datagrams end before.
 */

#define NEIGH_WINDOW_MS  2000

#if defined(CONFIG_NET_ARP_SEND_QUEUE)
#  define NEIGH_WINDOW4  (CONFIG_ARP_SEND_MAXTRIES * CONFIG_ARP_SEND_DELAYMSEC)
#else
#  define NEIGH_WINDOW4  0
#endif

#if defined(CONFIG_NET_NEIGHBOR_SEND_QUEUE)
#  define NEIGH_WINDOW6  (CONFIG_NET_NEIGHBOR_MAXTRIES * \
                          CONFIG_NET_NEIGHBOR_DELAYMSEC)
#else
#  define NEIGH_WINDOW6  0
#endif

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct neigh_state_s
{
  int       tap;
  int       sd;
  int       lo;
  int       family;
  uint8_t   peer[16];        /* The address of the peer */
  uint8_t   self[16];
  int       alen;            /* The size of an address */
  int       len;             /* Data in the last datagram */
  uint16_t  seq;             /* Its number */
  int       flags;           /* For the thread that sends */
  ssize_t   sent;            /* Its result */
  int       err;
  long      ms;              /* The time that sendto() needed */
  volatile bool done;
  uint8_t   frame[CONFIG_NET_TUN_PKTSIZE + ETH_LEN];
};

/****************************************************************************
 * Private Data
 ****************************************************************************/

static struct neigh_state_s g_neigh;
static uint8_t g_neigh_data[NEIGH_LONG];
static const uint8_t g_neigh_mac[6] =
{
  0x02, 0x00, 0x00, 0x4f, 0x00, 0x02
};

/* Each case has its own peer, so no case finds the entry of another one */

static uint8_t g_neigh_host = 1;

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static uint16_t neigh_csum(FAR const uint8_t *p, int n, uint32_t sum)
{
  int i;

  for (i = 0; i < n; i++)
    {
      sum += (i & 1) != 0 ? p[i] : p[i] << 8;
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return (uint16_t)~sum;
}

static void neigh_put16(FAR uint8_t *p, uint16_t v)
{
  p[0] = v >> 8;
  p[1] = v & 0xff;
}

static void neigh_addr(FAR uint8_t *addr, int family, uint8_t host)
{
  memset(addr, 0, 16);
  if (family == AF_INET)
    {
      addr[0] = NEIGH_NET4 >> 24;
      addr[1] = (NEIGH_NET4 >> 16) & 0xff;
      addr[3] = host;
    }
  else
    {
      addr[0]  = 0xfd;            /* fd00:4f::/64 */
      addr[3]  = 0x4f;
      addr[15] = host;
    }
}

static socklen_t neigh_sockaddr(FAR struct sockaddr_storage *ss, int family,
                                FAR const uint8_t *addr)
{
  FAR struct sockaddr_in6 *sin6 = (FAR struct sockaddr_in6 *)ss;
  FAR struct sockaddr_in *sin   = (FAR struct sockaddr_in *)ss;

  memset(ss, 0, sizeof(*ss));
  if (family == AF_INET)
    {
      sin->sin_family = AF_INET;
      sin->sin_port   = htons(NEIGH_PORT);
      memcpy(&sin->sin_addr, addr, 4);
      return sizeof(*sin);
    }

  sin6->sin6_family = AF_INET6;
  sin6->sin6_port   = htons(NEIGH_PORT);
  memcpy(&sin6->sin6_addr, addr, 16);
  return sizeof(*sin6);
}

/* A TAP device with an address, and a UDP socket */

static int neigh_open(FAR struct neigh_state_s *st, int family)
{
  FAR struct sockaddr_in *sin;
  struct timeval tv;
  struct ifreq ifr;
  int ret;

  st->family = family;
  st->alen   = family == AF_INET ? 4 : 16;
  neigh_addr(st->self, family, 1);
  neigh_addr(st->peer, family, ++g_neigh_host);

  st->tap = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  st->sd  = socket(family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  st->lo  = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (st->tap < 0 || st->sd < 0 || st->lo < 0)
    {
      return -errno;
    }

  memset(&ifr, 0, sizeof(ifr));
  ifr.ifr_flags = IFF_TAP;
  if (ioctl(st->tap, TUNSETIFF, (unsigned long)&ifr) < 0)
    {
      return -errno;
    }

  if (family == AF_INET)
    {
      sin             = (FAR struct sockaddr_in *)&ifr.ifr_addr;
      sin->sin_family = AF_INET;
      memcpy(&sin->sin_addr, st->self, 4);
      ret = ioctl(st->sd, SIOCSIFADDR, (unsigned long)&ifr);
      sin->sin_addr.s_addr = htonl(0xffffff00);
      ret |= ioctl(st->sd, SIOCSIFNETMASK, (unsigned long)&ifr);
    }
  else
    {
#ifdef CONFIG_NET_IPv6
      FAR struct sockaddr_in6 *sin6;
      struct lifreq lifr;

      memset(&lifr, 0, sizeof(lifr));
      strlcpy(lifr.lifr_name, ifr.ifr_name, IFNAMSIZ);
      sin6              = (FAR struct sockaddr_in6 *)&lifr.lifr_addr;
      sin6->sin6_family = AF_INET6;
      memcpy(&sin6->sin6_addr, st->self, 16);
      ret = ioctl(st->sd, SIOCSLIFADDR, (unsigned long)&lifr);
      memset(&sin6->sin6_addr, 0, 16);
      memset(&sin6->sin6_addr, 0xff, 8);
      ret |= ioctl(st->sd, SIOCSLIFNETMASK, (unsigned long)&lifr);
#else
      ret = -1;
#endif
    }

  if (ret < 0)
    {
      return -errno;
    }

  ifr.ifr_flags = IFF_UP;
  if (ioctl(st->sd, SIOCSIFFLAGS, (unsigned long)&ifr) < 0)
    {
      return -errno;
    }

  /* A send that waits must not stop the test forever */

  tv.tv_sec  = 0;
  tv.tv_usec = 100000;
  return setsockopt(st->sd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* What is in the frame?  Sets the number and the size of a datagram. */

static int neigh_classify(FAR struct neigh_state_s *st, int n)
{
  FAR const uint8_t *p = st->frame + ETH_LEN;
  int type;

  if (n < ETH_LEN + ARP_LEN)
    {
      return NEIGH_NONE;
    }

  type = (st->frame[12] << 8) | st->frame[13];
  if (st->family == AF_INET)
    {
      if (type == 0x0806 && p[7] == 1 && memcmp(p + 24, st->peer, 4) == 0)
        {
          return NEIGH_REQUEST;
        }

      if (type != 0x0800 || p[9] != IPPROTO_UDP ||
          memcmp(p + 16, st->peer, 4) != 0)
        {
          return NEIGH_NONE;
        }

      p += IP4_LEN;
    }
  else
    {
      if (type != 0x86dd || n < ETH_LEN + IP6_LEN + UDP_LEN)
        {
          return NEIGH_NONE;
        }

      if (p[6] == IPPROTO_ICMPV6 && p[IP6_LEN] == 135 &&
          memcmp(p + IP6_LEN + 8, st->peer, 16) == 0)
        {
          return NEIGH_REQUEST;
        }

      if (p[6] != IPPROTO_UDP || memcmp(p + 24, st->peer, 16) != 0)
        {
          return NEIGH_NONE;
        }

      p += IP6_LEN;
    }

  /* The frame must go to the hardware address of the peer */

  assert_memory_equal(st->frame, g_neigh_mac, 6);
  st->len = ((p[4] << 8) | p[5]) - UDP_LEN;
  assert_true(st->len >= sizeof(st->seq));
  memcpy(&st->seq, p + UDP_LEN, sizeof(st->seq));
  return NEIGH_DATA;
}

/* The next request or datagram that comes to the peer */

static int neigh_read(FAR struct neigh_state_s *st, int timeout)
{
  struct pollfd pfd;
  int ret;

  for (; ; )
    {
      pfd.fd      = st->tap;
      pfd.events  = POLLIN;
      pfd.revents = 0;
      if (poll(&pfd, 1, timeout) != 1)
        {
          return NEIGH_NONE;
        }

      ret = read(st->tap, st->frame, sizeof(st->frame));
      ret = ret < 0 ? NEIGH_NONE : neigh_classify(st, ret);
      if (ret != NEIGH_NONE)
        {
          return ret;
        }
    }
}

/* The peer tells its hardware address */

static void neigh_reply(FAR struct neigh_state_s *st)
{
  uint8_t frame[ETH_LEN + IP6_LEN + NA_LEN];
  FAR uint8_t *p = frame + ETH_LEN;
  size_t len;
  ssize_t ret;

  memset(frame, 0, sizeof(frame));
  memcpy(frame + 6, g_neigh_mac, 6);
  if (st->family == AF_INET)
    {
      neigh_put16(frame + 12, 0x0806);
      neigh_put16(p, 1);
      neigh_put16(p + 2, 0x0800);
      p[4] = 6;
      p[5] = 4;
      neigh_put16(p + 6, 2);
      memcpy(p + 8, g_neigh_mac, 6);
      memcpy(p + 14, st->peer, 4);
      memcpy(p + 24, st->self, 4);
      len = ETH_LEN + ARP_LEN;
    }
  else
    {
      FAR uint8_t *na = p + IP6_LEN;

      neigh_put16(frame + 12, 0x86dd);
      p[0] = 0x60;
      p[5] = NA_LEN;
      p[6] = IPPROTO_ICMPV6;
      p[7] = 255;
      memcpy(p + 8, st->peer, 16);
      memcpy(p + 24, st->self, 16);
      na[0] = 136;                /* Neighbor Advertisement */
      na[4] = 0x60;               /* Solicited, override */
      memcpy(na + 8, st->peer, 16);
      na[24] = 2;                 /* Target link-layer address */
      na[25] = 1;
      memcpy(na + 26, g_neigh_mac, 6);
      neigh_put16(na + 2, neigh_csum(p + 8, 32 + NA_LEN,
                                     NA_LEN + IPPROTO_ICMPV6));
      len = ETH_LEN + IP6_LEN + NA_LEN;
    }

  ret = write(st->tap, frame, len);
  assert_int_equal(ret, len);
}

static ssize_t neigh_send(FAR struct neigh_state_s *st, uint16_t seq,
                          size_t len, int flags)
{
  struct sockaddr_storage ss;
  socklen_t slen = neigh_sockaddr(&ss, st->family, st->peer);

  memcpy(g_neigh_data, &seq, sizeof(seq));
  return sendto(st->sd, g_neigh_data, len, flags,
                (FAR struct sockaddr *)&ss, slen);
}

/* Something else can still use the network: a datagram over lo arrives */

static void neigh_check_lo(FAR struct neigh_state_s *st)
{
  struct sockaddr_storage ss;
  struct sockaddr_in sin;
  struct pollfd pfd;
  ssize_t ret;

  memset(&sin, 0, sizeof(sin));
  sin.sin_family      = AF_INET;
  sin.sin_port        = htons(NEIGH_PORT + 1);
  sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  memcpy(&ss, &sin, sizeof(sin));
  ret = bind(st->lo, (FAR struct sockaddr *)&ss, sizeof(sin));
  assert_return_code(ret, errno);
  ret = sendto(st->lo, g_neigh_data, NEIGH_LONG, MSG_DONTWAIT,
               (FAR struct sockaddr *)&ss, sizeof(sin));
  assert_int_equal(ret, NEIGH_LONG);

  pfd.fd      = st->lo;
  pfd.events  = POLLIN;
  pfd.revents = 0;
  ret = poll(&pfd, 1, NEIGH_WAIT_MS);
  assert_int_equal(ret, 1);
  ret = recv(st->lo, g_neigh_data, NEIGH_LONG, MSG_DONTWAIT);
  assert_int_equal(ret, NEIGH_LONG);
}

static FAR void *neigh_sender(FAR void *arg)
{
  FAR struct neigh_state_s *st = arg;
  struct timespec start;
  struct timespec end;

  clock_gettime(CLOCK_MONOTONIC, &start);
  st->sent = neigh_send(st, 1, 32, st->flags);
  st->err  = errno;
  clock_gettime(CLOCK_MONOTONIC, &end);
  st->ms   = (end.tv_sec - start.tv_sec) * 1000 +
             (end.tv_nsec - start.tv_nsec) / 1000000;
  st->done = true;
  return NULL;
}

/* A send that must not wait returns before the peer answers:  the peer only
 * answers after the send returned, so a send that waits for it fails.
 */

static void neigh_nowait(int family, int flags, bool queue)
{
  FAR struct neigh_state_s *st = &g_neigh;
  bool request = false;
  pthread_t thread;
  ssize_t ret;

  assert_int_equal(neigh_open(st, family), 0);
  if (flags == 0)
    {
      ret = fcntl(st->sd, F_SETFL, O_NONBLOCK);
      assert_return_code(ret, errno);
    }

  st->flags = flags;
  ret = pthread_create(&thread, NULL, neigh_sender, st);
  assert_int_equal(ret, 0);
  while (!st->done)
    {
      request |= neigh_read(st, 10) == NEIGH_REQUEST;
    }

  pthread_join(thread, NULL);
  print_message("sendto() returned %zd after %ld ms\n", st->sent, st->ms);
  assert_return_code(st->sent, st->err);
  assert_int_equal(st->sent, 32);

  /* It has asked for the address */

  assert_true(request || neigh_read(st, NEIGH_WAIT_MS) == NEIGH_REQUEST);
  neigh_reply(st);
  if (queue)
    {
      assert_int_equal(neigh_read(st, NEIGH_WAIT_MS), NEIGH_DATA);
      assert_int_equal(st->seq, 1);
      assert_int_equal(st->len, 32);
    }

  ret = neigh_send(st, 2, 32, flags);
  assert_int_equal(ret, 32);
  assert_int_equal(neigh_read(st, NEIGH_WAIT_MS), NEIGH_DATA);
  assert_int_equal(st->seq, 2);
}

/* A send that may wait does it, and its datagram is not lost */

static void neigh_wait(int family)
{
  FAR struct neigh_state_s *st = &g_neigh;
  pthread_t thread;
  int first;
  int second;
  int ret;

  assert_int_equal(neigh_open(st, family), 0);
  ret = pthread_create(&thread, NULL, neigh_sender, st);
  assert_int_equal(ret, 0);

  first = neigh_read(st, NEIGH_WAIT_MS);
  if (first == NEIGH_REQUEST)
    {
      neigh_reply(st);
    }

  second = neigh_read(st, NEIGH_WAIT_MS);
  pthread_join(thread, NULL);

  assert_int_equal(first, NEIGH_REQUEST);
  assert_return_code(st->sent, st->err);
  assert_int_equal(second, NEIGH_DATA);
  assert_int_equal(st->seq, 1);
}

/* Send more datagrams than there are I/O buffers to a peer that is silent.
 * Returns how many the stack accepted.
 */

static int neigh_send_all(FAR struct neigh_state_s *st)
{
  int count = 0;
  int tries = 0;

  while (count < NEIGH_COUNT && tries < 5)
    {
      /* The TAP device only has space for one request */

      while (neigh_read(st, 0) != NEIGH_NONE);

      if (neigh_send(st, count, NEIGH_LONG, MSG_DONTWAIT) == NEIGH_LONG)
        {
          count++;
          tries = 0;
        }
      else
        {
          tries++;
        }
    }

  return count;
}

/* The datagrams that wait for the address leave I/O buffers for others */

static void neigh_flood(int family)
{
  FAR struct neigh_state_s *st = &g_neigh;
  int count;
  int kept;
  int ret;

  assert_int_equal(neigh_open(st, family), 0);
  count = neigh_send_all(st);
  print_message("%d of %d datagrams were sent\n", count, NEIGH_COUNT);
  neigh_check_lo(st);
  assert_int_equal(count, NEIGH_COUNT);

  /* The first ones were kept, in their order */

  while (neigh_read(st, 0) != NEIGH_NONE);
  neigh_reply(st);
  for (kept = 0; neigh_read(st, NEIGH_IDLE_MS) == NEIGH_DATA; kept++)
    {
      assert_int_equal(st->seq, kept);
    }

  assert_in_range(kept, 1, NEIGH_COUNT - 1);

  /* And new ones arrive again */

  ret = neigh_send(st, NEIGH_COUNT, 32, MSG_DONTWAIT);
  assert_int_equal(ret, 32);
  assert_int_equal(neigh_read(st, NEIGH_WAIT_MS), NEIGH_DATA);
  assert_int_equal(st->seq, NEIGH_COUNT);
  print_message("%d of %d datagrams were kept\n", kept, NEIGH_COUNT);
}

/* The ARP table only has permanent entries, so there is no entry where a
 * datagram for another host can wait.  It is lost, but not its buffers.
 */

#ifdef CONFIG_NET_ARP
static void neigh_full(void)
{
  FAR struct neigh_state_s *st = &g_neigh;
  FAR struct sockaddr_in *sin;
  struct arpreq req;
  uint8_t addr[16];
  int count;
  int ret;
  int i;

  assert_int_equal(neigh_open(st, AF_INET), 0);
  memset(&req, 0, sizeof(req));
  sin                  = (FAR struct sockaddr_in *)&req.arp_pa;
  sin->sin_family      = AF_INET;
  req.arp_ha.sa_family = ARPHRD_ETHER;
  req.arp_flags        = ATF_PERM;
  memcpy(req.arp_ha.sa_data, g_neigh_mac, 6);
  for (i = 0; i < CONFIG_NET_ARPTAB_SIZE; i++)
    {
      neigh_addr(addr, AF_INET, 200 + i);
      memcpy(&sin->sin_addr, addr, 4);
      ret = ioctl(st->sd, SIOCSARP, (unsigned long)&req);
      assert_return_code(ret, errno);
    }

  count = neigh_send_all(st);
  print_message("%d of %d datagrams were sent\n", count, NEIGH_COUNT);
  neigh_check_lo(st);
  assert_int_equal(count, NEIGH_COUNT);
}
#endif

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_tun_neigh_setup, test_tun_neigh_teardown
 ****************************************************************************/

int test_tun_neigh_setup(FAR void **state)
{
  memset(&g_neigh, 0, sizeof(g_neigh));
  g_neigh.tap = -1;
  g_neigh.sd  = -1;
  g_neigh.lo  = -1;
  return 0;
}

int test_tun_neigh_teardown(FAR void **state)
{
  close(g_neigh.sd);
  close(g_neigh.lo);
  close(g_neigh.tap);
  return 0;
}

/****************************************************************************
 * Name: test_tun_neigh_*4
 ****************************************************************************/

#ifdef CONFIG_NET_ARP
void test_tun_neigh_dontwait4(FAR void **state)
{
#ifdef CONFIG_NET_ARP_SEND
  skip();  /* This option waits in each send */
#endif
  neigh_nowait(AF_INET, MSG_DONTWAIT, NEIGH_WINDOW4 > 0);
}

void test_tun_neigh_nonblock4(FAR void **state)
{
#ifdef CONFIG_NET_ARP_SEND
  skip();  /* This option waits in each send */
#endif
  neigh_nowait(AF_INET, 0, NEIGH_WINDOW4 > 0);
}

void test_tun_neigh_wait4(FAR void **state)
{
#if !defined(CONFIG_NET_ARP_SEND) && !defined(CONFIG_NET_ARP_SEND_QUEUE)
  skip();
#endif
  neigh_wait(AF_INET);
}

void test_tun_neigh_flood4(FAR void **state)
{
#ifdef CONFIG_NET_ARP_SEND
  skip();  /* This option waits in each send */
#endif
  if (NEIGH_WINDOW4 < NEIGH_WINDOW_MS)
    {
      skip();
    }

  neigh_flood(AF_INET);
}

void test_tun_neigh_full4(FAR void **state)
{
#if !defined(CONFIG_NET_ARP_SEND_QUEUE) || defined(CONFIG_NET_ARP_SEND)
  skip();
#endif
  neigh_full();
}
#endif

/****************************************************************************
 * Name: test_tun_neigh_*6
 ****************************************************************************/

#ifdef CONFIG_NET_ICMPv6
void test_tun_neigh_dontwait6(FAR void **state)
{
#ifdef CONFIG_NET_NEIGHBOR_SEND
  skip();  /* This option waits in each send */
#endif
  neigh_nowait(AF_INET6, MSG_DONTWAIT, NEIGH_WINDOW6 > 0);
}

void test_tun_neigh_nonblock6(FAR void **state)
{
#ifdef CONFIG_NET_NEIGHBOR_SEND
  skip();  /* This option waits in each send */
#endif
  neigh_nowait(AF_INET6, 0, NEIGH_WINDOW6 > 0);
}

void test_tun_neigh_wait6(FAR void **state)
{
#if !defined(CONFIG_NET_NEIGHBOR_SEND) && \
    !defined(CONFIG_NET_NEIGHBOR_SEND_QUEUE)
  skip();
#endif
  neigh_wait(AF_INET6);
}

void test_tun_neigh_flood6(FAR void **state)
{
#ifdef CONFIG_NET_NEIGHBOR_SEND
  skip();  /* This option waits in each send */
#endif
  if (NEIGH_WINDOW6 < NEIGH_WINDOW_MS)
    {
      skip();
    }

  neigh_flood(AF_INET6);
}
#endif
