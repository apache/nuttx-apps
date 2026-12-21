/****************************************************************************
 * apps/testing/nettest/mcast/test_mcast_mld.c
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
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cmocka.h>
#include <nuttx/net/tun.h>

#include "test_mcast.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define TEST_GROUP      "ff05::1234"   /* Joined by the test */
#define TEST_OTHER      "ff05::5678"   /* Only reported by another host */

#define MLD_QUERY       130            /* ICMPv6 types */
#define MLD_V1REPORT    131
#define MLD_V1DONE      132
#define MLD_V2REPORT    143

#define TO_INCLUDE      3              /* Record types, RFC 3810 5.2.12 */
#define IS_EXCLUDE      2
#define TO_EXCLUDE      4

#define IPV6_LEN        40
#define TIMEOUT         3000           /* Milliseconds to wait for a packet */

/****************************************************************************
 * Private Types
 ****************************************************************************/

struct mld_link_s
{
  int          sd;
  int          tun;
  unsigned int ifindex;
  struct ifreq ifr;
};

/****************************************************************************
 * Private Functions
 ****************************************************************************/

/* Open a TUN device with the address fe80::1 and bring it up */

static int mld_open(FAR struct mld_link_s *link)
{
  FAR struct sockaddr_in6 *sin6;
  struct lifreq lifr;

  memset(&link->ifr, 0, sizeof(link->ifr));
  link->sd  = socket(AF_INET6, SOCK_DGRAM, 0);
  link->tun = open("/dev/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (link->sd < 0 || link->tun < 0)
    {
      return -errno;
    }

  link->ifr.ifr_flags = IFF_TUN;
  if (ioctl(link->tun, TUNSETIFF, (unsigned long)&link->ifr) < 0)
    {
      return -errno;
    }

  memset(&lifr, 0, sizeof(lifr));
  strlcpy(lifr.lifr_name, link->ifr.ifr_name, IFNAMSIZ);
  sin6              = (FAR struct sockaddr_in6 *)&lifr.lifr_addr;
  sin6->sin6_family = AF_INET6;
  inet_pton(AF_INET6, "fe80::1", &sin6->sin6_addr);
  if (ioctl(link->sd, SIOCSLIFADDR, (unsigned long)&lifr) < 0)
    {
      return -errno;
    }

  link->ifr.ifr_flags = IFF_UP;
  if (ioctl(link->sd, SIOCSIFFLAGS, (unsigned long)&link->ifr) < 0)
    {
      return -errno;
    }

  link->ifindex = if_nametoindex(link->ifr.ifr_name);
  return 0;
}

static void mld_close(FAR struct mld_link_s *link)
{
  link->ifr.ifr_flags = 0;
  ioctl(link->sd, SIOCSIFFLAGS, (unsigned long)&link->ifr);
  close(link->tun);
  close(link->sd);
}

static int mld_member(FAR struct mld_link_s *link, int option)
{
  struct ipv6_mreq mreq;

  inet_pton(AF_INET6, TEST_GROUP, &mreq.ipv6mr_multiaddr);
  mreq.ipv6mr_interface = link->ifindex;
  return setsockopt(link->sd, IPPROTO_IPV6, option, &mreq, sizeof(mreq));
}

/* Wait for a Report or Done message for the group.  Return its type; for an
 * MLDv2 Report, return the type of the record.
 */

static int mld_read(FAR struct mld_link_s *link, FAR const char *group,
                    int timeout)
{
  struct in6_addr addr;
  uint8_t pkt[256];
  int off;
  int n;

  inet_pton(AF_INET6, group, &addr);
  for (; timeout > 0; timeout -= 10)
    {
      while ((n = read(link->tun, pkt, sizeof(pkt))) > 0)
        {
          /* Skip the IPv6 header and the Hop-by-Hop Options header */

          off = IPV6_LEN;
          if (n > off + 8 && pkt[6] == 0)
            {
              off += (pkt[off + 1] + 1) * 8;
            }

          if (n >= off + 28 && pkt[off] == MLD_V2REPORT &&
              memcmp(&pkt[off + 12], &addr, sizeof(addr)) == 0)
            {
              return pkt[off + 10] == 0 && pkt[off + 11] == 0 ?
                     pkt[off + 8] : -EINVAL;
            }

          if (n >= off + 24 &&
              (pkt[off] == MLD_V1REPORT || pkt[off] == MLD_V1DONE) &&
              memcmp(&pkt[off + 8], &addr, sizeof(addr)) == 0)
            {
              return pkt[off];
            }
        }

      usleep(10 * 1000);
    }

  return -ETIMEDOUT;
}

/* Give an MLD message from fe80::99 to the host */

static int mld_inject(FAR struct mld_link_s *link, FAR const char *dest,
                      FAR const uint8_t *mld, int len)
{
  uint8_t pkt[128];
  uint32_t sum = len + IPPROTO_ICMPV6;
  int i;

  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 0x60;
  pkt[5] = len;
  pkt[6] = IPPROTO_ICMPV6;
  pkt[7] = 1;
  inet_pton(AF_INET6, "fe80::99", &pkt[8]);
  inet_pton(AF_INET6, dest, &pkt[24]);
  memcpy(&pkt[IPV6_LEN], mld, len);

  for (i = 8; i < IPV6_LEN + len; i += 2)
    {
      sum += pkt[i] << 8 | pkt[i + 1];
    }

  while (sum >> 16)
    {
      sum = (sum & 0xffff) + (sum >> 16);
    }

  sum = ~sum;
  pkt[IPV6_LEN + 2] = sum >> 8;
  pkt[IPV6_LEN + 3] = sum;
  return write(link->tun, pkt, IPV6_LEN + len) == IPV6_LEN + len ? 0 : -1;
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

/****************************************************************************
 * Name: test_mcast_mld_records
 ****************************************************************************/

void test_mcast_mld_records(FAR void **state)
{
  static const uint8_t query[28] =
  {
    MLD_QUERY
  };

  uint8_t report[28] =
  {
    MLD_V2REPORT, 0, 0, 0, 0, 0, 0, 1, TO_EXCLUDE
  };

  struct mld_link_s link;
  int other = -ETIMEDOUT;
  int rec[5];
  int ret;

  ret = mld_open(&link);
  if (ret == 0)
    {
      /* A join, and its repetition after one second */

      rec[0] = mld_member(&link, IPV6_JOIN_GROUP);
      rec[1] = mld_read(&link, TEST_GROUP, TIMEOUT);
      rec[2] = mld_read(&link, TEST_GROUP, TIMEOUT);

      /* Wait until no more Reports come, then query */

      while (mld_read(&link, TEST_GROUP, 1500) >= 0)
        {
        }

      mld_inject(&link, "ff02::1", query, sizeof(query));
      rec[3] = mld_read(&link, TEST_GROUP, TIMEOUT);

      /* Another host joins a group: this host does not report it */

      inet_pton(AF_INET6, TEST_OTHER, &report[12]);
      mld_inject(&link, "ff02::16", report, sizeof(report));
      mld_inject(&link, "ff02::1", query, sizeof(query));
      other  = mld_read(&link, TEST_OTHER, 500);

      mld_member(&link, IPV6_LEAVE_GROUP);
      rec[4] = mld_read(&link, TEST_GROUP, TIMEOUT);
    }

  mld_close(&link);

  assert_int_equal(ret, 0);
  assert_int_equal(rec[0], 0);
  assert_int_equal(rec[1], TO_EXCLUDE);
  assert_int_equal(rec[2], TO_EXCLUDE);
  assert_int_equal(rec[3], IS_EXCLUDE);
  assert_int_equal(rec[4], TO_INCLUDE);
  assert_int_equal(other, -ETIMEDOUT);
}

/****************************************************************************
 * Name: test_mcast_mld_v1
 ****************************************************************************/

void test_mcast_mld_v1(FAR void **state)
{
  static const uint8_t query[24] =
  {
    MLD_QUERY
  };

  struct mld_link_s link;
  int rec[2];
  int ret;

  ret = mld_open(&link);
  if (ret == 0)
    {
      mld_member(&link, IPV6_JOIN_GROUP);
      while (mld_read(&link, TEST_GROUP, 1500) >= 0)
        {
        }

      /* An MLDv1 query is shorter: it starts the compatibility mode */

      mld_inject(&link, "ff02::1", query, sizeof(query));
      rec[0] = mld_read(&link, TEST_GROUP, TIMEOUT);
      mld_member(&link, IPV6_LEAVE_GROUP);
      rec[1] = mld_read(&link, TEST_GROUP, TIMEOUT);
    }

  mld_close(&link);

  assert_int_equal(ret, 0);
  assert_int_equal(rec[0], MLD_V1REPORT);
  assert_int_equal(rec[1], MLD_V1DONE);
}
