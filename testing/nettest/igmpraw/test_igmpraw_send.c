/****************************************************************************
 * apps/testing/nettest/igmpraw/test_igmpraw_send.c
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
#include <poll.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <cmocka.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/uio.h>

#include "test_igmpraw.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define IGMPRAW_SEND_WAIT   500   /* Milliseconds for a packet to come out */
#define IGMPRAW_SEND_NONE   300   /* Milliseconds to wait for no packet */
#define IGMPRAW_UNICAST     "10.0.0.99"
#define IGMPRAW_UNICAST2    "10.0.1.99"
#define IGMPRAW_TTL_DEFAULT 64    /* IP_TTL_DEFAULT of the stack */

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* The ones' complement sum of buf: 0 if a checksum in it is right */

static uint16_t igmpraw_sum(FAR const uint8_t *buf, size_t len)
{
  uint32_t sum = 0;
  size_t i;

  for (i = 0; i + 1 < len; i += 2)
    {
      sum += (uint32_t)((buf[i] << 8) | buf[i + 1]);
    }

  while ((sum >> 16) != 0)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  return (uint16_t)~sum;
}

/* Open a raw IGMP socket whose send gives up after one second, so that a
 * failed case does not hang the suite.
 */

static int igmpraw_send_socket(FAR struct igmpraw_s *fx)
{
  struct timeval tv;
  int sd;

  sd = test_igmpraw_open(fx, IPPROTO_IGMP);
  assert_true(sd >= 0);

  tv.tv_sec  = 1;
  tv.tv_usec = 0;
  assert_int_equal(setsockopt(sd, SOL_SOCKET, SO_SNDTIMEO, &tv,
                              sizeof(tv)), 0);
  return sd;
}

/* Build an 8-byte IGMPv2 query for group (NULL: a general query) with a
 * right checksum.
 */

static void igmpraw_query(FAR uint8_t *msg, FAR const char *group)
{
  uint8_t pkt[IGMPRAW_PKTSIZE];

  test_igmpraw_igmp(pkt, IGMPRAW_ALLSYSTEMS, IGMPRAW_QUERY, 100, group,
                    false);
  memcpy(msg, &pkt[IGMPRAW_IPHDRLEN], IGMPRAW_LEN);
}

/* sendto() the message to dst: the result, or -errno */

static int igmpraw_sendto(int sd, FAR const uint8_t *msg, size_t len,
                          FAR const char *dst)
{
  struct sockaddr_in to;
  ssize_t ret;

  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  inet_pton(AF_INET, dst, &to.sin_addr);
  ret = sendto(sd, msg, len, 0, (FAR struct sockaddr *)&to, sizeof(to));
  return ret < 0 ? -errno : (int)ret;
}

/* Read from a TUN device until an IPv4 packet of protocol proto comes out
 * (for IGMP, a query), or timeout milliseconds pass.  Its length or 0.
 */

static int igmpraw_capture(int tun, uint8_t proto, FAR uint8_t *buf,
                           size_t size, int timeout)
{
  struct pollfd pfd;
  ssize_t n;

  pfd.fd     = tun;
  pfd.events = POLLIN;
  while (poll(&pfd, 1, timeout) > 0 && (pfd.revents & POLLIN) != 0)
    {
      n = read(tun, buf, size);
      if (n < 20 || (buf[0] >> 4) != 4 || buf[9] != proto)
        {
          continue;
        }

      if (proto != IGMPRAW_PROTO_IGMP ||
          buf[(buf[0] & 0x0f) * 4] == IGMPRAW_QUERY)
        {
          return (int)n;
        }
    }

  return 0;
}

/* Set IP_MULTICAST_IF with a struct ip_mreqn: 0 or -errno */

static int igmpraw_mcast_if(int sd, unsigned int ifindex)
{
  struct ip_mreqn mreq;

  memset(&mreq, 0, sizeof(mreq));
  mreq.imr_ifindex = ifindex;
  return setsockopt(sd, IPPROTO_IP, IP_MULTICAST_IF, &mreq,
                    sizeof(mreq)) < 0 ? -errno : 0;
}

/* Set an int socket option at IPPROTO_IP: 0 or -errno */

static int igmpraw_setint(int sd, int option, int value)
{
  return setsockopt(sd, IPPROTO_IP, option, &value, sizeof(value)) < 0 ?
         -errno : 0;
}

/* Send a general query to 224.0.0.1 and return the TTL of the packet on
 * the TUN device, or -1 if none comes out.
 */

static int igmpraw_query_ttl(FAR struct igmpraw_s *fx, int sd)
{
  uint8_t msg[IGMPRAW_LEN];
  uint8_t buf[IGMPRAW_PKTSIZE];

  igmpraw_query(msg, NULL);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  if (igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf, sizeof(buf),
                      IGMPRAW_SEND_WAIT) == 0)
    {
      return -1;
    }

  return buf[8];
}

/* Discard what a TUN device holds */

static void igmpraw_flush(int tun)
{
  uint8_t buf[IGMPRAW_PKTSIZE];

  while (read(tun, buf, sizeof(buf)) > 0)
    {
    }
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_igmpraw_send_query
 *
 * Description:
 *   A general and a group-specific query sent on the TUN device, checked
 *   byte by byte: IPv4 with the Router Alert option, TTL 1, protocol 2,
 *   the source address of the device, the destination, a right header
 *   checksum, and the IGMP message as given (its checksum included).
 *
 ****************************************************************************/

void test_igmpraw_send_query(FAR void **state)
{
  static const uint8_t ra[4] =
    {
      0x94, 0x04, 0x00, 0x00
    };

  FAR struct igmpraw_s *fx = *state;
  FAR const char *group[2] =
    {
      NULL, IGMPRAW_GROUP
    };

  FAR const char *dst[2] =
    {
      IGMPRAW_ALLSYSTEMS, IGMPRAW_GROUP
    };

  uint8_t buf[IGMPRAW_PKTSIZE];
  uint8_t msg[IGMPRAW_LEN];
  uint8_t addr[4];
  int sd;
  int n;
  int i;

  test_igmpraw_settle(fx);
  sd = igmpraw_send_socket(fx);
  assert_int_equal(igmpraw_mcast_if(sd, if_nametoindex(fx->ifname)), 0);

  for (i = 0; i < 2; i++)
    {
      igmpraw_query(msg, group[i]);
      assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), dst[i]),
                       IGMPRAW_LEN);

      n = igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf, sizeof(buf),
                          IGMPRAW_SEND_WAIT);
      assert_int_equal(n, IGMPRAW_IGMPLEN);

      assert_int_equal(buf[0], 0x46);                  /* IPv4, 24 bytes */
      assert_int_equal((buf[2] << 8) | buf[3], IGMPRAW_IGMPLEN);
      assert_int_equal(buf[8], 1);                     /* TTL */
      assert_int_equal(buf[9], IGMPRAW_PROTO_IGMP);
      assert_memory_equal(&buf[20], ra, sizeof(ra));   /* Router Alert */
      inet_pton(AF_INET, IGMPRAW_IFADDR, addr);
      assert_memory_equal(&buf[12], addr, 4);
      inet_pton(AF_INET, dst[i], addr);
      assert_memory_equal(&buf[16], addr, 4);
      assert_int_equal(igmpraw_sum(buf, IGMPRAW_IPHDRLEN), 0);
      assert_memory_equal(&buf[IGMPRAW_IPHDRLEN], msg, IGMPRAW_LEN);
      assert_int_equal(igmpraw_sum(&buf[IGMPRAW_IPHDRLEN], IGMPRAW_LEN), 0);
    }
}

/****************************************************************************
 * Name: test_igmpraw_send_ttl
 *
 * Description:
 *   As on Linux: IP_MULTICAST_TTL sets the TTL of a multicast message
 *   (also as one byte), -1 restores 1, and with 0 the message does not
 *   leave the host.  IP_TTL sets the TTL of a unicast message, -1
 *   restores the default, and 0 is not valid.
 *
 ****************************************************************************/

void test_igmpraw_send_ttl(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t buf[IGMPRAW_PKTSIZE];
  uint8_t msg[IGMPRAW_LEN];
  uint8_t ttl8 = 3;
  int sd;

  test_igmpraw_settle(fx);
  sd = igmpraw_send_socket(fx);
  assert_int_equal(igmpraw_mcast_if(sd, if_nametoindex(fx->ifname)), 0);

  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, 5), 0);
  assert_int_equal(igmpraw_query_ttl(fx, sd), 5);

  assert_int_equal(setsockopt(sd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl8,
                              sizeof(ttl8)), 0);
  assert_int_equal(igmpraw_query_ttl(fx, sd), 3);

  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, -1), 0);
  assert_int_equal(igmpraw_query_ttl(fx, sd), 1);

  /* TTL 0: sendto() succeeds, nothing goes out */

  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, 0), 0);
  igmpraw_query(msg, NULL);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_NONE), 0);

  /* IP_TTL is for unicast and does not change multicast */

  assert_int_equal(igmpraw_setint(sd, IP_TTL, 0), -EINVAL);
  assert_int_equal(igmpraw_setint(sd, IP_TTL, 7), 0);
  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, -1), 0);
  assert_int_equal(igmpraw_query_ttl(fx, sd), 1);

  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_UNICAST),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(buf[8], 7);

  assert_int_equal(igmpraw_setint(sd, IP_TTL, -1), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_UNICAST),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(buf[8], IGMPRAW_TTL_DEFAULT);
}

/****************************************************************************
 * Name: test_igmpraw_send_device
 *
 * Description:
 *   With two TUN devices: the routing lookup picks the device of a unicast
 *   address; IP_MULTICAST_IF (an index, a struct ip_mreq or a struct
 *   in_addr) picks the device of a multicast message; SO_BINDTODEVICE wins
 *   over IP_MULTICAST_IF.
 *
 ****************************************************************************/

void test_igmpraw_send_device(FAR void **state)
{
  FAR struct igmpraw_s *fx = *state;
  uint8_t buf[IGMPRAW_PKTSIZE];
  uint8_t msg[IGMPRAW_LEN];
  struct ip_mreq mreq;
  struct in_addr addr;
  unsigned int idx1;
  unsigned int idx2;
  int sd;

  if (test_igmpraw_tun2(fx) != 0)
    {
      print_message("  no second TUN device (TUN_NINTERFACES < 2)\n");
      skip();
    }

  test_igmpraw_settle(fx);
  igmpraw_flush(fx->tun2);
  idx1 = if_nametoindex(fx->ifname);
  idx2 = if_nametoindex(fx->ifname2);
  sd   = igmpraw_send_socket(fx);
  igmpraw_query(msg, NULL);

  /* Lookup: a unicast address on the second device */

  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_UNICAST2),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun2, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_NONE), 0);

  /* IP_MULTICAST_IF by index: the second, then the first device */

  assert_int_equal(igmpraw_mcast_if(sd, idx2), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun2, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_NONE), 0);

  assert_int_equal(igmpraw_mcast_if(sd, idx1), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(igmpraw_capture(fx->tun2, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_NONE), 0);

  /* IP_MULTICAST_IF by local address: struct ip_mreq, struct in_addr */

  memset(&mreq, 0, sizeof(mreq));
  inet_pton(AF_INET, IGMPRAW_IFADDR2, &mreq.imr_interface);
  assert_int_equal(setsockopt(sd, IPPROTO_IP, IP_MULTICAST_IF, &mreq,
                              sizeof(mreq)), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun2, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);

  inet_pton(AF_INET, IGMPRAW_IFADDR, &addr);
  assert_int_equal(setsockopt(sd, IPPROTO_IP, IP_MULTICAST_IF, &addr,
                              sizeof(addr)), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);

#ifdef CONFIG_NET_BINDTODEVICE
  /* SO_BINDTODEVICE (second) wins over IP_MULTICAST_IF (first), and
   * IP_MULTICAST_IF cannot name another device than the bound one.
   */

  assert_int_equal(setsockopt(sd, SOL_SOCKET, SO_BINDTODEVICE, fx->ifname2,
                              strlen(fx->ifname2) + 1), 0);
  assert_int_equal(igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS),
                   IGMPRAW_LEN);
  assert_int_equal(igmpraw_capture(fx->tun2, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_WAIT),
                   IGMPRAW_IGMPLEN);
  assert_int_equal(igmpraw_capture(fx->tun, IGMPRAW_PROTO_IGMP, buf,
                                   sizeof(buf), IGMPRAW_SEND_NONE), 0);
  assert_int_equal(igmpraw_mcast_if(sd, idx1), -EINVAL);
  assert_int_equal(igmpraw_mcast_if(sd, idx2), 0);
#endif
}

/****************************************************************************
 * Name: test_igmpraw_send_errors
 *
 * Description:
 *   The errors of sendto() and of the options on a raw IGMP socket.
 *
 ****************************************************************************/

void test_igmpraw_send_errors(FAR void **state)
{
  static uint8_t big[2000];
  FAR struct igmpraw_s *fx = *state;
  struct sockaddr_in to;
  struct msghdr mh;
  struct iovec iov[2];
  struct ifreq ifr;
  uint8_t msg[IGMPRAW_LEN];
  uint16_t shortval = 1;
  int ret;
  int sd;
  int cd;

  test_igmpraw_settle(fx);
  sd = igmpraw_send_socket(fx);
  igmpraw_query(msg, NULL);
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  inet_pton(AF_INET, IGMPRAW_ALLSYSTEMS, &to.sin_addr);

  /* Shorter than an IGMP message, no address, a short address */

  assert_int_equal(igmpraw_sendto(sd, msg, 4, IGMPRAW_ALLSYSTEMS), -EINVAL);
  ret = send(sd, msg, sizeof(msg), 0);
  assert_int_equal(ret < 0 ? -errno : ret, -EDESTADDRREQ);
  ret = sendto(sd, msg, sizeof(msg), 0, (FAR struct sockaddr *)&to, 4);
  assert_int_equal(ret < 0 ? -errno : ret, -EINVAL);

  /* Two iovecs */

  memset(&mh, 0, sizeof(mh));
  iov[0].iov_base = msg;
  iov[0].iov_len  = 4;
  iov[1].iov_base = &msg[4];
  iov[1].iov_len  = 4;
  mh.msg_name     = &to;
  mh.msg_namelen  = sizeof(to);
  mh.msg_iov      = iov;
  mh.msg_iovlen   = 2;
  ret = sendmsg(sd, &mh, 0);
  assert_int_equal(ret < 0 ? -errno : ret, -ENOTSUP);

  /* Larger than the device can send */

  assert_int_equal(igmpraw_sendto(sd, big, sizeof(big), IGMPRAW_ALLSYSTEMS),
                   -EMSGSIZE);

  /* IP_MULTICAST_IF: no such device or address, a short value */

  assert_int_equal(igmpraw_mcast_if(sd, 200), -EADDRNOTAVAIL);
  inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
  ret = setsockopt(sd, IPPROTO_IP, IP_MULTICAST_IF, &to.sin_addr,
                   sizeof(to.sin_addr));
  assert_int_equal(ret < 0 ? -errno : ret, -EADDRNOTAVAIL);
  ret = setsockopt(sd, IPPROTO_IP, IP_MULTICAST_IF, &shortval,
                   sizeof(shortval));
  assert_int_equal(ret < 0 ? -errno : ret, -EINVAL);

  /* TTL out of range */

  assert_int_equal(igmpraw_setint(sd, IP_TTL, 256), -EINVAL);
  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, 256), -EINVAL);
  assert_int_equal(igmpraw_setint(sd, IP_MULTICAST_TTL, -2), -EINVAL);

  /* A device that is down */

  if (test_igmpraw_tun2(fx) != 0)
    {
      return;
    }

  cd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  assert_true(cd >= 0);
  memset(&ifr, 0, sizeof(ifr));
  strlcpy(ifr.ifr_name, fx->ifname2, sizeof(ifr.ifr_name));
  ret = ioctl(cd, SIOCGIFFLAGS, (unsigned long)&ifr);
  if (ret == 0)
    {
      ifr.ifr_flags &= ~IFF_UP;
      ret = ioctl(cd, SIOCSIFFLAGS, (unsigned long)&ifr);
    }

  close(cd);
  assert_int_equal(ret, 0);

  assert_int_equal(igmpraw_mcast_if(sd, if_nametoindex(fx->ifname2)), 0);
  ret = igmpraw_sendto(sd, msg, sizeof(msg), IGMPRAW_ALLSYSTEMS);
  print_message("  send on a device that is down: %d\n", ret);
  assert_true(ret == -EHOSTUNREACH || ret == -ENETUNREACH);
}
